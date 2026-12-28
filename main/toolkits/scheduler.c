#include "scheduler.h"
#include "common.h"
#include "level.h"
#include "file.h"
#include <ccoreAPI.h>
#include <ccoreUtils.h>   /* claw_utf8_valid_len() / claw_tool_find() / claw_util_parseparam() */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "cJSON.h"

/*
 * Scheduler：定时任务工具组。
 *   - 任务表 s_store->tasks[32]（PSRAM 分配）：每 SCHED_TICK_SEC 秒 tick 一次；
 *     文本模式（tool 为空）：到点把 task 文本通过 trigger 投递给 LLM；
 *     工具模式（tool 非空）：到点在独立线程里按 tool 名定位当前 profile 的
 *     claw_tool，解析 args（JSON 对象字符串）为 claw_toolparameter 数组并执行，
 *     结束后通过 trigger 把结果文本通知 telegramBot。
 * 触发回调与传输层解耦：由 telegramBot 注入（telegrambot_trigger）。
 */
#define SCHED_MAX          32
#define SCHED_TASK_MAX     512
#define SCHED_TOOL_MAX     64
#define SCHED_ARGS_MAX     256
#define SCHED_TICK_SEC     10
#define SCHED_TASK_STACK   4096
#define SCHED_TOOL_STACK   6144
#define SCHED_TOOL_PARAMMAX 7
#define SCHED_NOTIFY_MAX   2048
#define SCHED_TOOL_OUT_MAX SCHED_NOTIFY_MAX
#define SCHED_LOAD_MAX     2048
#define SCHED_HDR_MAX      (SCHED_TASK_MAX + SCHED_TOOL_MAX + 64)   /* 工具完成通知头预留 */

typedef struct {
    void* profile;              /* 归属 profile（指针唯一） */
    int   interval;             /* 距下次触发的剩余秒数，每 tick 递减，<=0 触发 */
    int   period;               /* <=0：单次延时任务，触发即删；>0：循环任务，触发后 interval 重置为 period */
    char  task[SCHED_TASK_MAX]; /* 触发时投递给 LLM 的文本 / 工具模式下的任务描述 */
    char  tool[SCHED_TOOL_MAX]; /* 空：文本模式；非空：到期执行该工具 */
    char  args[SCHED_ARGS_MAX]; /* 工具参数的 JSON 对象字符串 */
    char  active;
    volatile char running;      /* 定时工具线程正在运行（循环任务跳过重入，clear 检测后提前返回） */
} sched_task_t;

/* 任务表统一放 PSRAM（CLAW_CALLOC），避免 ~28KB 静态 .bss 占用内部 RAM */
typedef struct {
    sched_task_t tasks[SCHED_MAX];
} sched_store_t;

static sched_store_t*    s_store = NULL;
static SemaphoreHandle_t s_mutex = NULL;
static sched_trigger_fn  s_trigger = NULL;
static TaskHandle_t      s_thread = NULL;
static volatile uint8_t  s_run = 0;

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

/* 任务表按需分配在 PSRAM；已分配返回 1 */
static char sched_store_ensure(void)
{
    if (s_store) return 1;
    s_store = (sched_store_t*)CLAW_CALLOC(1, sizeof(*s_store));
    if (!s_store) ESP_LOGE(TAG, "failed to allocate scheduler store");
    return s_store ? 1 : 0;
}

static void sched_tool_thread(void* arg)
{
    sched_task_t* r = (sched_task_t*)arg;
    sched_trigger_fn fn;
    sched_lock();
    fn = s_trigger;
    sched_unlock();

    /* 单块 PSRAM 缓冲：头部直接写在开头，工具输出写到头部之后的最终位置，
       结束后整块所有权转交 trigger 回调（事件 CleanUp 用 CLAW_FREE 释放）。 */
    char* buf = (char*)CLAW_MALLOC(SCHED_HDR_MAX + SCHED_TOOL_OUT_MAX);
    if (buf) {
        int hlen = snprintf(buf, SCHED_HDR_MAX,
                            "[Scheduled tool finished] %s (%s)\n", r->task, r->tool);
        if (hlen < 0) hlen = 0;
        if (hlen >= SCHED_HDR_MAX) hlen = SCHED_HDR_MAX - 1;
        char* out = buf + hlen;
        out[0] = '\0';
        claw_profile* pf = (claw_profile*)r->profile;
        claw_tool* target = pf ? claw_tool_find(pf, r->tool) : NULL;

        cJSON* jo = cJSON_Parse(r->args[0] ? r->args : "{}");
        if (!jo || !cJSON_IsObject(jo)) {
            snprintf(out, SCHED_TOOL_OUT_MAX, "invalid 'args' JSON object");
        } else if (!target || !target->tool) {
            snprintf(out, SCHED_TOOL_OUT_MAX, "tool not found or not enabled: %s", r->tool);
        } else {
            claw_toolparameter params[SCHED_TOOL_PARAMMAX];
            memset(params, 0, sizeof(params));
            unsigned int pnum = claw_util_parseparam(jo, params, SCHED_TOOL_PARAMMAX);
            out[0] = '\0';
            target->tool(r->profile, params, pnum, out, SCHED_TOOL_OUT_MAX);   /* 工具入口自带 LEVEL_GUARD */
            out[SCHED_TOOL_OUT_MAX - 1] = '\0';
        }
        if (jo) cJSON_Delete(jo);

        /* 限制通知长度（按 UTF-8 边界截断） */
        size_t olen = strlen(out);
        if (olen > SCHED_NOTIFY_MAX) {
            olen = claw_utf8_valid_len(out, SCHED_NOTIFY_MAX);
            out[olen] = '\0';
        }

        if (fn) fn(r->profile, buf);
        else CLAW_FREE(buf);
    } else if (fn) {
        char* oom = CLAW_STRDUP("[Scheduled tool finished] out of memory");
        if (oom) fn(r->profile, oom);
    }

    /* 通知完成后才清 running：scheduler_clear() 据此判断是否仍有后台任务 */
    sched_lock();
    r->running = 0;
    sched_unlock();

    vTaskDelete(NULL);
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
            if (!s_store || !s_store->tasks[i].active) { sched_unlock(); continue; }
            sched_task_t* t = &s_store->tasks[i];
            t->interval -= SCHED_TICK_SEC;
            if (t->interval > 0) { sched_unlock(); continue; }

            pf = t->profile;
            if (!t->tool[0]) {
                /* 文本模式：锁内复制出独立副本，解锁后把所有权交给 trigger（不再经中间缓冲二次拷贝） */
                char* text = CLAW_STRDUP(t->task);
                if (t->period > 0)
                    t->interval = t->period;
                else
                    t->active = 0;
                fn = s_trigger;
                sched_unlock();
                if (text) {
                    if (fn) fn(pf, text);
                    else CLAW_FREE(text);
                }
                continue;
            }

            if (t->running) {
                /* 工具任务上一次仍在运行：跳过本次触发 */
                if (t->period > 0)
                    t->interval = t->period;
                else
                    t->active = 0;
                sched_unlock();
                continue;
            }

            /* 工具模式：置 running 后把任务槽位地址交给独立线程执行 */
            t->running = 1;
            if (t->period > 0)
                t->interval = t->period;
            else
                t->active = 0;
            sched_unlock();

            if (xTaskCreate(sched_tool_thread, "sched_tool", SCHED_TOOL_STACK,
                            t, 5, NULL) != pdPASS) {
                ESP_LOGW(TAG, "failed to create tool task for #%d", i);
                sched_lock();
                t->running = 0;
                sched_unlock();
            }
        }
    }
    s_thread = NULL;
    vTaskDelete(NULL);
}

static char scheduler_start(void)
{
    sched_lock();   /* 确保锁已初始化 */
    char ok = sched_store_ensure();
    sched_unlock();
    if (!ok) return 0;
    if (s_run || s_thread) return 1;

    s_run = 1;
    if (xTaskCreate(sched_thread, "sched", SCHED_TASK_STACK, NULL, 5, &s_thread) != pdPASS) {
        s_run = 0;
        ESP_LOGW(TAG, "failed to create scheduler task");
        return 0;
    }
    ESP_LOGI(TAG, "scheduler started");
    return 1;
}

void scheduler_set_trigger(sched_trigger_fn fn)
{
    sched_lock();
    s_trigger = fn;
    sched_unlock();
}

char scheduler_clear(void* pf)
{
    if (!pf) return 1;
    sched_lock();
    if (s_store) {
        /* 有后台工具任务仍在运行：不做任何清理，直接让调用方提示用户等待 */
        for (int i = 0; i < SCHED_MAX; i++)
            if (s_store->tasks[i].running && s_store->tasks[i].profile == pf) {
                sched_unlock();
                return 0;
            }
        for (int i = 0; i < SCHED_MAX; i++)
            if (s_store->tasks[i].active && s_store->tasks[i].profile == pf)
                s_store->tasks[i].active = 0;
    }
    sched_unlock();
    return 1;
}

/* ------------------------------------------------------------------ */
/* 定时任务表操作                                                      */
/* ------------------------------------------------------------------ */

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

/* 添加任务：period_s <= 0 为单次延时任务，> 0 为每 period_s 秒重复的循环任务；
   tool 非空时到期执行该工具（args 为 JSON 对象字符串）；成功返回 1 */
static char sched_add(void* pf, int delay_s, int period_s, const char* task,
                      const char* tool, const char* args)
{
    if (!pf || !task || !task[0]) return 0;
    sched_norm(&delay_s, &period_s);

    sched_lock();
    if (!s_store) { sched_unlock(); return 0; }
    int slot = -1;
    for (int i = 0; i < SCHED_MAX; i++)
        if (!s_store->tasks[i].active && !s_store->tasks[i].running) { slot = i; break; }
    if (slot < 0) { sched_unlock(); return 0; }

    sched_task_t* t = &s_store->tasks[slot];
    memset(t, 0, sizeof(*t));
    t->profile = pf;
    t->interval = delay_s;
    t->period = period_s;
    /* 按 UTF-8 字符边界截断，避免在多字节字符中间切断，产生残缺字节序列 */
    unsigned int n = claw_utf8_valid_len(task, sizeof(t->task) - 1);
    memcpy(t->task, task, n);
    t->task[n] = '\0';
    if (tool && tool[0]) {
        n = claw_utf8_valid_len(tool, sizeof(t->tool) - 1);
        memcpy(t->tool, tool, n);
        t->tool[n] = '\0';
        if (args && args[0]) {
            n = claw_utf8_valid_len(args, sizeof(t->args) - 1);
            memcpy(t->args, args, n);
            t->args[n] = '\0';
        }
    }
    t->active = 1;
    sched_unlock();
    return 1;
}

/* 判断某 profile 下是否已有相同任务（load 去重用） */
static char sched_dup(void* pf, const char* task, int period_s,
                      const char* tool, const char* args)
{
    if (!task) task = "";
    if (!tool) tool = "";
    if (!args) args = "";
    sched_lock();
    if (!s_store) { sched_unlock(); return 0; }
    for (int i = 0; i < SCHED_MAX; i++)
        if (s_store->tasks[i].active && s_store->tasks[i].profile == pf &&
            s_store->tasks[i].period == period_s &&
            strcmp(s_store->tasks[i].task, task) == 0 &&
            strcmp(s_store->tasks[i].tool, tool) == 0 &&
            strcmp(s_store->tasks[i].args, args) == 0) {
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
    LEVEL_GUARD(pf, "Scheduler", output, limit);
    claw_tool_out_clear(output, limit);
    const char* task = claw_tool_param_str(inputs, size, "task");
    if (!task || !task[0]) {
        snprintf(output, limit, "missing 'task'");
        return;
    }
    const char* tool = claw_tool_param_str(inputs, size, "tool");
    const char* args = claw_tool_param_str(inputs, size, "args");
    if (tool && !tool[0]) tool = NULL;
    if (tool && args && args[0]) {
        cJSON* chk = cJSON_Parse(args);
        if (!chk || !cJSON_IsObject(chk)) {
            if (chk) cJSON_Delete(chk);
            snprintf(output, limit, "invalid 'args': expect a JSON object string");
            return;
        }
        cJSON_Delete(chk);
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

    if (sched_add(pf, delay, period, task, tool, args)) {
        if (tool) {
            if (period > 0)
                snprintf(output, limit, "scheduled every %d s (first in %d s): %s [tool: %s]",
                         period, delay, task, tool);
            else
                snprintf(output, limit, "scheduled in %d s: %s [tool: %s]",
                         delay, task, tool);
        } else if (period > 0)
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
    LEVEL_GUARD(pf, "Scheduler", output, limit);
    claw_tool_out_clear(output, limit);
    (void)inputs; (void)size;

    int n = 0;
    sched_lock();
    if (s_store) {
        for (int i = 0; i < SCHED_MAX; i++) {
            sched_task_t* t = &s_store->tasks[i];
            if (!t->active || t->profile != pf) continue;
            n++;
            if (t->period > 0)
                claw_tool_cat(output, limit, "%d. [every %d s, next in %d s] %s",
                              n, t->period, t->interval, t->task);
            else
                claw_tool_cat(output, limit, "%d. [in %d s] %s",
                              n, t->interval, t->task);
            if (t->tool[0])
                claw_tool_cat(output, limit, " [tool: %s args: %s%s]",
                              t->tool, t->args[0] ? t->args : "{}",
                              t->running ? ", running" : "");
            claw_tool_cat(output, limit, "\n");
        }
    }
    sched_unlock();
    if (n == 0)
        snprintf(output, limit, "no scheduled tasks");
}

static void claw_sched_cancel(void* pf, claw_toolparameter* inputs,
                              unsigned int size, char* output, unsigned int limit)
{
    LEVEL_GUARD(pf, "Scheduler", output, limit);
    claw_tool_out_clear(output, limit);
    int index = 0;
    if (!claw_tool_param_int(inputs, size, "index", &index)) {
        snprintf(output, limit, "missing 'index'");
        return;
    }

    sched_lock();
    int n = 0;
    if (s_store) {
        for (int i = 0; i < SCHED_MAX; i++) {
            sched_task_t* t = &s_store->tasks[i];
            if (!t->active || t->profile != pf) continue;
            n++;
            if (n == index) {
                if (t->running) {
                    snprintf(output, limit,
                             "Task #%d with tool '%s' is running in background currently, "
                             "please try again later", index, t->tool);
                    sched_unlock();
                    return;
                }
                t->active = 0;
                sched_unlock();
                snprintf(output, limit, "cancelled task #%d", index);
                return;
            }
        }
    }
    sched_unlock();
    snprintf(output, limit, "no such task #%d", index);
}

static void claw_sched_load(void* pf, claw_toolparameter* inputs,
                            unsigned int size, char* output, unsigned int limit)
{
    LEVEL_GUARD(pf, "Scheduler", output, limit);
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
    /* 文件内容缓冲放 PSRAM 临时分配，解析后立即释放 */
    char* jbuf = (char*)CLAW_MALLOC(SCHED_LOAD_MAX);
    if (!jbuf) {
        fclose(f);
        snprintf(output, limit, "out of memory");
        return;
    }
    size_t len = fread(jbuf, 1, SCHED_LOAD_MAX - 1, f);
    jbuf[len] = '\0';
    fclose(f);

    cJSON* obj = cJSON_Parse(jbuf);
    CLAW_FREE(jbuf);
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
            cJSON* tj = cJSON_GetObjectItem(t, "tool");
            cJSON* aj = cJSON_GetObjectItem(t, "args");
            if (!cJSON_IsNumber(p)) p = cJSON_GetObjectItem(t, "period_seconds");
            if (!cJSON_IsString(m) || !m->valuestring[0])
                continue;
            const char* tool = (cJSON_IsString(tj) && tj->valuestring && tj->valuestring[0])
                               ? tj->valuestring : NULL;
            char* args_alloc = NULL;
            const char* args = NULL;
            if (tool) {
                if (cJSON_IsString(aj) && aj->valuestring)
                    args = aj->valuestring;
                else if (aj)
                    args_alloc = cJSON_PrintUnformatted(aj);
                if (args_alloc)
                    args = args_alloc;
            }
            int period_s = cJSON_IsNumber(p) ? (int)p->valuedouble : 0;
            int delay_s;
            if (cJSON_IsNumber(d)) delay_s = (int)d->valuedouble;
            else if (period_s > 0) delay_s = period_s;   /* 循环任务省略 delay_seconds：首次延时=周期 */
            else { if (args_alloc) free(args_alloc); continue; }
            sched_norm(&delay_s, &period_s);
            if (sched_dup(pf, m->valuestring, period_s, tool, args)) {  /* 重复跳过 */
                if (args_alloc) free(args_alloc);
                continue;
            }
            if (!sched_add(pf, delay_s, period_s, m->valuestring, tool, args)) { /* 超量停止 */
                if (args_alloc) free(args_alloc);
                break;
            }
            if (args_alloc) free(args_alloc);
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
        .description = "Schedule a task: when it fires, either the task text is sent to the assistant as a system round "
                       "(text mode), or a tool is executed directly in a background thread and its result is sent to the assistant "
                       "(tool mode). "
                       "TWO MODES: "
                       "(1) Recurring (long-term) task: set period_seconds > 0. It fires every period_seconds seconds, "
                       "repeatedly, until cancelled with sched_cancel or the profile is stopped. Use this for daily "
                       "reminders, periodic checks, etc. - do NOT stack multiple one-shot tasks for that. "
                       "(2) One-shot delayed task: omit period_seconds (or set <= 0). It fires once after delay_seconds. "
                       "delay_seconds is the delay until the FIRST firing; for recurring tasks it defaults to period_seconds. "
                       "TOOL MODE: set 'tool' to an enabled tool name (e.g. list, read, nvs_get) and 'args' to a JSON object "
                       "encoded as a string (e.g. \"{\\\"path\\\":\\\"notes.txt\\\"}\"). The tool runs directly at firing time; "
                       "its output is reported back as a message. 'task' is still required and describes the task. "
                       "Scheduler ticks every 10 s, so the effective resolution is 10 s and the minimum period is 10 s. "
                       "Examples: one-shot text {\"delay_seconds\":30,\"task\":\"remind me to ...\"}; "
                       "recurring text every hour {\"delay_seconds\":60,\"period_seconds\":3600,\"task\":\"check ...\"}; "
                       "tool task {\"delay_seconds\":30,\"task\":\"list notes\",\"tool\":\"list\",\"args\":\"{\\\"path\\\":\\\"\\\"}\"}.",
        .parameters = "{\"type\":\"object\",\"properties\":{"
                      "\"delay_seconds\":{\"type\":\"integer\",\"description\":\"Seconds until the first firing. Required for one-shot tasks; for recurring tasks defaults to period_seconds.\"},"
                      "\"period_seconds\":{\"type\":\"integer\",\"description\":\"Recurring interval in seconds. > 0 makes it a repeating long-term task (min 10); omit or <= 0 for a one-shot task.\"},"
                      "\"task\":{\"type\":\"string\",\"description\":\"Task description; in text mode it is handed to the assistant each time it fires\"},"
                      "\"tool\":{\"type\":\"string\",\"description\":\"Optional. Enabled tool name to execute when the task fires (tool mode). Omit for text mode.\"},"
                      "\"args\":{\"type\":\"string\",\"description\":\"Optional. Tool arguments as a JSON object encoded in a string, e.g. {\\\"path\\\":\\\"a.txt\\\"}\"}},"
                      "\"required\":[\"task\"]}",
        .tool = claw_sched_add,
    },
    {
        .name = "sched_list",
        .description = "List this profile's pending tasks with their index (the index is used by sched_cancel). "
                       "Tool-mode tasks also show their tool name and args.",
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
                       "Optional tool mode: add \"tool\":\"<enabled tool name>\" and \"args\":{...} (JSON object or JSON string); "
                       "the tool runs directly when the task fires and its result is reported back. "
                       "Example: {\"tasks\":[{\"delay_seconds\":10,\"period\":86400,\"task\":\"send daily weather report\"},"
                       "{\"delay_seconds\":30,\"task\":\"one-off reminder\"},"
                       "{\"delay_seconds\":60,\"period\":3600,\"task\":\"list notes\",\"tool\":\"list\",\"args\":{\"path\":\"\"}}]}. "
                       "Scheduler ticks every 10 s, so period is rounded up to at least 10 s. "
                       "Duplicates (same task text, period, tool and args) and overflow are skipped.",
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
    if (!scheduler_start()) return ClawError;   /* 开启后台线程 + 初始化锁 + PSRAM 任务表 */
    return claw_toolkit_register(&tk);
}
