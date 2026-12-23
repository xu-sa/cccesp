#include "scheduler.h"
#include "common.h"
#include "file.h"
#include <ccoreUtils.h>   /* claw_utf8_valid_len()：按字符边界截断，避免切坏 UTF-8 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "cJSON.h"

/*
 * 定时任务工具组。
 * 架构（按需求）：
 *   - register 时开启后台线程 + 初始化线程锁；
 *   - 后台线程每 N 秒检查全局静态任务数组，interval 递减，<=0 触发；
 *   - 任务用 profile 指针归属（指针唯一标识用户），触发时通过注入的回调
 *     把任务文本投递给 LLM（PostEvent SystemRound）。
 * 触发回调与传输层解耦：由 telegramBot 注入，scheduler 不依赖 bot。
 */
#define SCHED_MAX        32
#define SCHED_TASK_MAX   512
#define SCHED_TICK_SEC   10
#define SCHED_TASK_STACK 4096

typedef struct {
    void* profile;              /* 归属 profile（指针唯一） */
    int   interval;             /* 距下次触发的剩余秒数，每 tick 递减，<=0 触发 */
    int   period;               /* <=0：单次延时任务，触发即删；>0：循环任务，触发后 interval 重置为 period */
    char  task[SCHED_TASK_MAX]; /* 触发时投递给 LLM 的文本 */
    char  active;
} sched_task_t;

static sched_task_t      s_tasks[SCHED_MAX];
static SemaphoreHandle_t s_mutex = NULL;
static sched_trigger_fn  s_trigger = NULL;
static TaskHandle_t      s_thread = NULL;
static volatile uint8_t  s_run = 0;
static char              s_trigger_text[SCHED_TASK_MAX];   /* 触发时的文本拷贝（避免栈上大缓存） */

static const char* TAG = "scheduler";

static void sched_lock(void)
{
    if (!s_mutex) s_mutex = xSemaphoreCreateMutex();
    if (s_mutex) xSemaphoreTake(s_mutex, portMAX_DELAY);
}

static void sched_unlock(void)
{
    if (s_mutex) xSemaphoreGive(s_mutex);
}

/* 后台线程：每 SCHED_TICK_SEC 秒检查一次任务数组 */
static void sched_thread(void* arg)
{
    (void)arg;
    while (s_run) {
        vTaskDelay(pdMS_TO_TICKS(SCHED_TICK_SEC * 1000));

        for (int i = 0; i < SCHED_MAX; i++) {
            void* pf = NULL;
            sched_trigger_fn fn;

            sched_lock();
            if (!s_tasks[i].active) { sched_unlock(); continue; }
            s_tasks[i].interval -= SCHED_TICK_SEC;
            if (s_tasks[i].interval > 0) { sched_unlock(); continue; }

            pf = s_tasks[i].profile;
            snprintf(s_trigger_text, sizeof(s_trigger_text), "%s", s_tasks[i].task);
            if (s_tasks[i].period > 0) {
                s_tasks[i].interval = s_tasks[i].period;   /* 循环任务：重装周期，继续保留 */
            } else {
                s_tasks[i].active = 0;                     /* 单次任务，触发即删 */
            }
            fn = s_trigger;
            sched_unlock();

            if (fn) fn(pf, s_trigger_text);
        }
    }
    s_thread = NULL;
    vTaskDelete(NULL);
}

static void scheduler_start(void)
{
    sched_lock();   /* 确保锁已初始化 */
    sched_unlock();
    if (s_run || s_thread) return;

    s_run = 1;
    if (xTaskCreate(sched_thread, "sched", SCHED_TASK_STACK, NULL, 5, &s_thread) != pdPASS) {
        s_run = 0;
        ESP_LOGW(TAG, "failed to create scheduler task");
    } else {
        ESP_LOGI(TAG, "scheduler started");
    }
}

void scheduler_set_trigger(sched_trigger_fn fn)
{
    sched_lock();
    s_trigger = fn;
    sched_unlock();
}

void scheduler_clear(void* pf)
{
    if (!pf) return;
    sched_lock();
    for (int i = 0; i < SCHED_MAX; i++)
        if (s_tasks[i].active && s_tasks[i].profile == pf)
            s_tasks[i].active = 0;
    sched_unlock();
}

/* 归一化任务时间参数：
 *   period_s > 0：循环任务，周期至少 1 个 tick（SCHED_TICK_SEC），delay_s <= 0 时首次触发用 period_s；
 *   period_s <= 0：单次延时任务，delay_s 至少 1 秒。 */
static void sched_norm(int* delay_s, int* period_s)
{
    if (*period_s > 0) {
        if (*period_s < SCHED_TICK_SEC) *period_s = SCHED_TICK_SEC;
        if (*delay_s < 1) *delay_s = *period_s;
    } else {
        *period_s = 0;
        if (*delay_s < 1) *delay_s = 1;
    }
}

/* 添加任务：period_s <= 0 为单次延时任务，> 0 为每 period_s 秒重复的循环任务；成功返回 1 */
static char sched_add(void* pf, int delay_s, int period_s, const char* task)
{
    if (!pf || !task) return 0;
    sched_norm(&delay_s, &period_s);

    sched_lock();
    int slot = -1;
    for (int i = 0; i < SCHED_MAX; i++)
        if (!s_tasks[i].active) { slot = i; break; }
    if (slot < 0) { sched_unlock(); return 0; }

    s_tasks[slot].profile = pf;
    s_tasks[slot].interval = delay_s;
    s_tasks[slot].period = period_s;
    /* 按 UTF-8 字符边界截断，避免在多字节字符中间切断，产生残缺字节序列 */
    unsigned int n = claw_utf8_valid_len(task, sizeof(s_tasks[slot].task) - 1);
    memcpy(s_tasks[slot].task, task, n);
    s_tasks[slot].task[n] = '\0';
    s_tasks[slot].active = 1;
    sched_unlock();
    return 1;
}

/* 判断某 profile 下是否已有相同文本且相同周期的任务（load 去重用） */
static char sched_dup(void* pf, const char* task, int period_s)
{
    sched_lock();
    for (int i = 0; i < SCHED_MAX; i++)
        if (s_tasks[i].active && s_tasks[i].profile == pf &&
            s_tasks[i].period == period_s &&
            strcmp(s_tasks[i].task, task) == 0) {
            sched_unlock();
            return 1;
        }
    sched_unlock();
    return 0;
}

/* ------------------------------------------------------------------ */
/* 工具函数                                                            */
/* ------------------------------------------------------------------ */

static void claw_sched_add(void* pf, claw_toolparameter* inputs,
                           unsigned int size, char* output, unsigned int limit)
{
    claw_tool_out_clear(output, limit);
    const char* task = claw_tool_param_str(inputs, size, "task");
    if (!task || !task[0]) {
        snprintf(output, limit, "missing 'task'");
        return;
    }
    int delay = 0, period = 0;
    int has_delay = claw_tool_param_int(inputs, size, "delay_seconds", &delay);
    /* period_seconds 为主，兼容 agent 写成 period */
    if (!claw_tool_param_int(inputs, size, "period_seconds", &period))
        claw_tool_param_int(inputs, size, "period", &period);

    if (period <= 0 && !has_delay) {
        snprintf(output, limit, "missing 'delay_seconds' for a one-shot task "
                                "(or give 'period_seconds' > 0 for a recurring task)");
        return;
    }
    sched_norm(&delay, &period);

    if (sched_add(pf, delay, period, task)) {
        if (period > 0)
            snprintf(output, limit, "scheduled every %d s (first in %d s): %s",
                     period, delay, task);
        else
            snprintf(output, limit, "scheduled in %d s: %s", delay, task);
    } else {
        snprintf(output, limit, "schedule failed (task list full?)");
    }
}

static void claw_sched_list(void* pf, claw_toolparameter* inputs,
                            unsigned int size, char* output, unsigned int limit)
{
    claw_tool_out_clear(output, limit);
    (void)inputs; (void)size;

    int n = 0;
    sched_lock();
    for (int i = 0; i < SCHED_MAX; i++) {
        if (!s_tasks[i].active || s_tasks[i].profile != pf) continue;
        n++;
        if (s_tasks[i].period > 0)
            claw_tool_cat(output, limit, "%d. [every %d s, next in %d s] %s\n",
                          n, s_tasks[i].period, s_tasks[i].interval, s_tasks[i].task);
        else
            claw_tool_cat(output, limit, "%d. [in %d s] %s\n",
                          n, s_tasks[i].interval, s_tasks[i].task);
    }
    sched_unlock();
    if (n == 0)
        snprintf(output, limit, "no scheduled tasks");
}

static void claw_sched_cancel(void* pf, claw_toolparameter* inputs,
                              unsigned int size, char* output, unsigned int limit)
{
    claw_tool_out_clear(output, limit);
    int index = 0;
    if (!claw_tool_param_int(inputs, size, "index", &index)) {
        snprintf(output, limit, "missing 'index'");
        return;
    }

    sched_lock();
    int n = 0;
    for (int i = 0; i < SCHED_MAX; i++) {
        if (!s_tasks[i].active || s_tasks[i].profile != pf) continue;
        n++;
        if (n == index) {
            s_tasks[i].active = 0;
            sched_unlock();
            snprintf(output, limit, "cancelled task #%d", index);
            return;
        }
    }
    sched_unlock();
    snprintf(output, limit, "no such task #%d", index);
}

static void claw_sched_load(void* pf, claw_toolparameter* inputs,
                            unsigned int size, char* output, unsigned int limit)
{
    claw_tool_out_clear(output, limit);
    (void)inputs; (void)size;

    /* 复用 file 工具组的路径组成（统一静态缓冲，无栈上大缓存） */
    char* path = file_workspace_path(pf, "scheduler.json");
    if (!path) {
        snprintf(output, limit, "workspace unavailable");
        return;
    }

    FILE* f = fopen(path, "r");
    if (!f) {
        snprintf(output, limit, "no scheduler.json in workspace");
        return;
    }
    static char jbuf[2048];
    size_t len = fread(jbuf, 1, sizeof(jbuf) - 1, f);
    jbuf[len] = '\0';
    fclose(f);

    cJSON* obj = cJSON_Parse(jbuf);
    if (!obj) {
        snprintf(output, limit, "invalid scheduler.json");
        return;
    }
    cJSON* tasks = cJSON_GetObjectItem(obj, "tasks");
    int loaded = 0;
    if (cJSON_IsArray(tasks)) {
        cJSON* t;
        cJSON_ArrayForEach(t, tasks) {
            cJSON* d = cJSON_GetObjectItem(t, "delay_seconds");
            cJSON* p = cJSON_GetObjectItem(t, "period");
            cJSON* m = cJSON_GetObjectItem(t, "task");
            if (!cJSON_IsNumber(p)) p = cJSON_GetObjectItem(t, "period_seconds");
            if (!cJSON_IsString(m) || !m->valuestring[0])
                continue;
            int period_s = cJSON_IsNumber(p) ? (int)p->valuedouble : 0;
            int delay_s;
            if (cJSON_IsNumber(d)) delay_s = (int)d->valuedouble;
            else if (period_s > 0) delay_s = period_s;   /* 循环任务省略 delay_seconds：首次延时=周期 */
            else continue;
            sched_norm(&delay_s, &period_s);
            if (sched_dup(pf, m->valuestring, period_s)) /* 重复跳过 */
                continue;
            if (!sched_add(pf, delay_s, period_s, m->valuestring))
                break;                                  /* 超量停止 */
            loaded++;
        }
    }
    cJSON_Delete(obj);
    snprintf(output, limit, "loaded %d task(s)", loaded);
}

/* ------------------------------------------------------------------ */

static const claw_tool tools[] = {
    {
        .name = "sched_add",
        .description = "Schedule a task: when it fires, the task text is sent to the assistant as a system round. "
                       "TWO MODES: "
                       "(1) Recurring (long-term) task: set period_seconds > 0. It fires every period_seconds seconds, "
                       "repeatedly, until cancelled with sched_cancel or the profile is stopped. Use this for daily "
                       "reminders, periodic checks, etc. - do NOT stack multiple one-shot tasks for that. "
                       "(2) One-shot delayed task: omit period_seconds (or set <= 0). It fires once after delay_seconds. "
                       "delay_seconds is the delay until the FIRST firing; for recurring tasks it defaults to period_seconds. "
                       "Scheduler ticks every 10 s, so the effective resolution is 10 s and the minimum period is 10 s. "
                       "Examples: one-shot {\"delay_seconds\":30,\"task\":\"remind me to ...\"}; "
                       "recurring every hour, first in 60 s {\"delay_seconds\":60,\"period_seconds\":3600,\"task\":\"check ...\"}.",
        .parameters = "{\"type\":\"object\",\"properties\":{"
                      "\"delay_seconds\":{\"type\":\"integer\",\"description\":\"Seconds until the first firing. Required for one-shot tasks; for recurring tasks defaults to period_seconds.\"},"
                      "\"period_seconds\":{\"type\":\"integer\",\"description\":\"Recurring interval in seconds. > 0 makes it a repeating long-term task (min 10); omit or <= 0 for a one-shot task.\"},"
                      "\"task\":{\"type\":\"string\",\"description\":\"Text handed to the assistant each time it fires\"}},"
                      "\"required\":[\"task\"]}",
        .tool = claw_sched_add,
    },
    {
        .name = "sched_list",
        .description = "List this profile's pending tasks with their index (the index is used by sched_cancel).",
        .parameters = "{\"type\":\"object\",\"properties\":{}}",
        .tool = claw_sched_list,
    },
    {
        .name = "sched_cancel",
        .description = "Cancel a pending task by the index shown in sched_list.",
        .parameters = "{\"type\":\"object\",\"properties\":{"
                      "\"index\":{\"type\":\"integer\",\"description\":\"1-based index from sched_list\"}},"
                      "\"required\":[\"index\"]}",
        .tool = claw_sched_cancel,
    },
    {
        .name = "sched_load",
        .description = "Load long-term / scheduled tasks from workspace/scheduler.json. "
                       "Expected JSON: {\"tasks\":[{...}]}. Per task: {\"task\":\"...\",\"delay_seconds\":N} is a one-shot task; "
                       "add \"period\":P with P > 0 to make it a recurring long-term task firing every P seconds "
                       "(if delay_seconds is omitted the first firing is after P seconds). "
                       "\"period_seconds\" is accepted as an alias of \"period\"; period <= 0 or missing means one-shot. "
                       "Example: {\"tasks\":[{\"delay_seconds\":10,\"period\":86400,\"task\":\"send daily weather report\"},"
                       "{\"delay_seconds\":30,\"task\":\"one-off reminder\"}]}. "
                       "Scheduler ticks every 10 s, so period is rounded up to at least 10 s. "
                       "Duplicates (same task text and period) and overflow are skipped.",
        .parameters = "{\"type\":\"object\",\"properties\":{}}",
        .tool = claw_sched_load,
    },
};

static const claw_toolkit tk = {
    .count = sizeof(tools) / sizeof(tools[0]),
    .name = "Scheduler",
    .tools = tools,
};

char toolkit_scheduler_register(void)
{
    scheduler_start();   /* 开启后台线程 + 初始化线程锁 */
    return claw_toolkit_register(&tk);
}
