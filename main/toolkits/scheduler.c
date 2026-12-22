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
    int   interval;             /* 剩余秒数，每 tick 递减，<=0 触发 */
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
            s_tasks[i].active = 0;                 /* 一次性任务，触发即删 */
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

/* 添加一个一次性任务；成功返回 1 */
static char sched_add(void* pf, int delay_s, const char* task)
{
    if (!pf || !task) return 0;
    if (delay_s < 1) delay_s = 1;

    sched_lock();
    int slot = -1;
    for (int i = 0; i < SCHED_MAX; i++)
        if (!s_tasks[i].active) { slot = i; break; }
    if (slot < 0) { sched_unlock(); return 0; }

    s_tasks[slot].profile = pf;
    s_tasks[slot].interval = delay_s;
    /* 按 UTF-8 字符边界截断，避免在多字节字符中间切断，产生残缺字节序列 */
    unsigned int n = claw_utf8_valid_len(task, sizeof(s_tasks[slot].task) - 1);
    memcpy(s_tasks[slot].task, task, n);
    s_tasks[slot].task[n] = '\0';
    s_tasks[slot].active = 1;
    sched_unlock();
    return 1;
}

/* 判断某 profile 下是否已有相同文本的任务（load 去重用） */
static char sched_dup(void* pf, const char* task)
{
    sched_lock();
    for (int i = 0; i < SCHED_MAX; i++)
        if (s_tasks[i].active && s_tasks[i].profile == pf &&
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
    int delay = 0;
    if (!claw_tool_param_int(inputs, size, "delay_seconds", &delay)) {
        snprintf(output, limit, "missing 'delay_seconds'");
        return;
    }
    const char* task = claw_tool_param_str(inputs, size, "task");
    if (!task || !task[0]) {
        snprintf(output, limit, "missing 'task'");
        return;
    }

    if (sched_add(pf, delay, task))
        snprintf(output, limit, "scheduled in %d s: %s", delay, task);
    else
        snprintf(output, limit, "schedule failed (task list full?)");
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
            cJSON* m = cJSON_GetObjectItem(t, "task");
            if (!cJSON_IsNumber(d) || !cJSON_IsString(m) || !m->valuestring[0])
                continue;
            if (sched_dup(pf, m->valuestring))      /* 重复跳过 */
                continue;
            if (!sched_add(pf, (int)d->valuedouble, m->valuestring))
                break;                              /* 超量停止 */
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
        .description = "Schedule a one-shot task: after delay_seconds the task text is sent to the assistant (as a system round).",
        .parameters = "{\"type\":\"object\",\"properties\":{"
                      "\"delay_seconds\":{\"type\":\"integer\",\"description\":\"Delay before firing (min 1)\"},"
                      "\"task\":{\"type\":\"string\",\"description\":\"Text handed to the assistant when it fires\"}},"
                      "\"required\":[\"delay_seconds\",\"task\"]}",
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
        .description = "Load tasks from workspace/scheduler.json. Expected JSON: {tasks:[{delay_seconds:N, task:'...'}]}. Duplicates and overflow are skipped.",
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
