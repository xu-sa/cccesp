#include "background.h"
#include "common.h"
#include "ota.h"
#include <ccoreUtils.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_err.h"

/*
 * 后台任务工具组。
 * 设计参考 scheduler.c：
 *   - 全局静态数组 s_slots[BG_MAX] 记录当前后台任务（profile、描述、TaskHandle）；
 *   - 每个任务由独立 FreeRTOS 任务执行，完成后自动清槽、释放资源并调用注入的
 *     trigger 钩子把结果文本发回 ClawCore；
 *   - agent 只能看到/取消自己 profile 下的任务；
 *   - 任务取消是协作式的：取消只置 cancelled 标志，由任务自己检查后退出，
 *     避免在 OTA 写 flash 期间强杀任务。
 */

#define BG_MAX           16
#define BG_DESC_MAX      128
#define BG_NOTIFY_MAX    512
#define BG_MIN_STACK     3072
#define BG_DEFAULT_PRIO  5
#define BG_OTA_STACK     8192
#define BG_OTA_PRIO      5

static const char* TAG = "background";

typedef struct bg_job {
    void*                 pf;          /* 归属 profile，clear 时置 NULL 表示不再通知 */
    char                  desc[BG_DESC_MAX];
    bg_job_fn             fn;
    void*                 arg;         /* 任务结束后由 wrapper free */
    volatile char         cancelled;   /* 协作式取消标志 */
    int                   slot;        /* 所在槽位（仅用于校验后清理） */
} bg_job_t;

typedef struct {
    void*        pf;
    TaskHandle_t handle;
    bg_job_t*    job;
    char         active;
} bg_slot_t;

static bg_slot_t       s_slots[BG_MAX];
static SemaphoreHandle_t s_mutex = NULL;
static bg_trigger_fn   s_trigger = NULL;

static void bg_lock(void)
{
    if (!s_mutex) s_mutex = xSemaphoreCreateMutex();
    if (s_mutex) xSemaphoreTake(s_mutex, portMAX_DELAY);
}

static void bg_unlock(void)
{
    if (s_mutex) xSemaphoreGive(s_mutex);
}

/* 后台任务入口：执行任务 → 清槽 → 通知 ClawCore → 自删 */
static void bg_task_entry(void* arg)
{
    bg_job_t* job = (bg_job_t*)arg;
    char* result = NULL;

    if (job && job->fn)
        result = job->fn(job->arg, &job->cancelled);
    if (job && job->arg) {
        free(job->arg);
        job->arg = NULL;
    }

    void* pf = NULL;
    bg_trigger_fn notify = NULL;
    char text[BG_NOTIFY_MAX];

    if (job) {
        bg_lock();
        if (job->pf) {                       /* clear() 过则不通知 */
            pf = job->pf;
            notify = s_trigger;
            snprintf(text, sizeof(text),
                     "[Background task finished] %s\n%s",
                     job->desc, (result && result[0]) ? result : "done");
        }
        int slot = job->slot;
        if (slot >= 0 && slot < BG_MAX && s_slots[slot].active &&
            s_slots[slot].job == job) {
            s_slots[slot].active = 0;
            s_slots[slot].job = NULL;
            s_slots[slot].pf = NULL;
            s_slots[slot].handle = NULL;
        }
        bg_unlock();
    }

    if (pf && notify) notify(pf, text);
    if (result) free(result);
    if (job) free(job);
    vTaskDelete(NULL);
}

int background_start(void* pf, const char* desc, bg_job_fn fn, void* arg,
                     unsigned int stack_size, unsigned int priority)
{
    if (!pf || !fn) return 0;
    if (stack_size < BG_MIN_STACK) stack_size = BG_MIN_STACK;
    if (priority == 0) priority = BG_DEFAULT_PRIO;

    bg_job_t* job = calloc(1, sizeof(*job));
    if (!job) return 0;
    job->pf  = pf;
    job->fn  = fn;
    job->arg = arg;
    job->slot = -1;

    if (desc && desc[0]) {
        /* 按 UTF-8 字符边界截断，避免切坏多字节字符 */
        unsigned int n = claw_utf8_valid_len(desc, sizeof(job->desc) - 1);
        memcpy(job->desc, desc, n);
        job->desc[n] = '\0';
    } else {
        snprintf(job->desc, sizeof(job->desc), "background task");
    }

    bg_lock();
    int slot = -1;
    for (int i = 0; i < BG_MAX; i++) {
        if (!s_slots[i].active) { slot = i; break; }
    }
    if (slot < 0) {
        bg_unlock();
        free(job);
        return 0;
    }
    s_slots[slot].active = 1;
    s_slots[slot].pf     = pf;
    s_slots[slot].job    = job;
    s_slots[slot].handle = NULL;
    job->slot = slot;
    bg_unlock();

    TaskHandle_t handle = NULL;
    if (xTaskCreate(bg_task_entry, "bg_task", stack_size, job,
                    priority, &handle) != pdPASS) {
        ESP_LOGW(TAG, "failed to create background task");
        bg_lock();
        if (s_slots[slot].active && s_slots[slot].job == job) {
            s_slots[slot].active = 0;
            s_slots[slot].job = NULL;
            s_slots[slot].pf = NULL;
            s_slots[slot].handle = NULL;
        }
        bg_unlock();
        free(job);
        return 0;
    }

    /* 任务可能在 xTaskCreate 返回前就执行完并清槽，需按 job 指针确认 */
    bg_lock();
    if (s_slots[slot].active && s_slots[slot].job == job)
        s_slots[slot].handle = handle;
    bg_unlock();
    return slot + 1;
}

void background_set_trigger(bg_trigger_fn fn)
{
    bg_lock();
    s_trigger = fn;
    bg_unlock();
}

void background_clear(void* pf)
{
    if (!pf) return;
    bg_lock();
    for (int i = 0; i < BG_MAX; i++) {
        if (!s_slots[i].active || s_slots[i].pf != pf) continue;
        bg_job_t* job = s_slots[i].job;
        if (job) {
            job->cancelled = 1;   /* 协作式取消，任务自行退出 */
            job->pf = NULL;       /* 不再向即将销毁的 profile 发通知 */
        }
        s_slots[i].active = 0;
        s_slots[i].job = NULL;
        s_slots[i].pf = NULL;
        s_slots[i].handle = NULL;
    }
    bg_unlock();
}

/* ------------------------------------------------------------------ */
/* OTA 后台任务                                                        */
/* ------------------------------------------------------------------ */

static char* ota_bg_job(void* arg, volatile char* cancelled)
{
    const char* url = (const char*)arg;
    char msg[192];
    msg[0] = '\0';
    esp_err_t err = ota_download(url, cancelled, msg, sizeof(msg));
    if (!msg[0])
        snprintf(msg, sizeof(msg), "OTA failed: %s", esp_err_to_name(err));
    return strdup(msg);
}

static void claw_bg_ota(void* pf, claw_toolparameter* inputs,
                        unsigned int size, char* output, unsigned int limit)
{
    claw_tool_out_clear(output, limit);
    const char* url = claw_tool_param_str(inputs, size, "url");
    if (!url || !url[0]) {
        snprintf(output, limit, "missing 'url'");
        return;
    }
    if (!ota_url_is_allowed(url)) {
        snprintf(output, limit,
                 "invalid URL: use https:// (or enable CONFIG_CLAWBOT_OTA_ALLOW_HTTP for http://)");
        return;
    }
    if (ota_is_busy()) {
        snprintf(output, limit, "OTA already in progress");
        return;
    }

    char* copy = strdup(url);
    if (!copy) {
        snprintf(output, limit, "out of memory");
        return;
    }

    char desc[BG_DESC_MAX];
    snprintf(desc, sizeof(desc), "OTA download: %s", url);
    if (!background_start(pf, desc, ota_bg_job, copy, BG_OTA_STACK, BG_OTA_PRIO)) {
        free(copy);
        snprintf(output, limit, "failed to start background task (task list full?)");
        return;
    }
    snprintf(output, limit, "OTA started in background; use bg_list to check status");
}

/* ------------------------------------------------------------------ */
/* 工具函数                                                            */
/* ------------------------------------------------------------------ */

static void claw_bg_list(void* pf, claw_toolparameter* inputs,
                         unsigned int size, char* output, unsigned int limit)
{
    claw_tool_out_clear(output, limit);
    (void)inputs; (void)size;

    int n = 0;
    bg_lock();
    for (int i = 0; i < BG_MAX; i++) {
        if (!s_slots[i].active || s_slots[i].pf != pf || !s_slots[i].job)
            continue;
        n++;
        claw_tool_cat(output, limit, "%d. [%s] %s\n", n,
                      s_slots[i].job->cancelled ? "cancelling" : "running",
                      s_slots[i].job->desc);
    }
    bg_unlock();
    if (n == 0)
        snprintf(output, limit, "no background tasks");
}

static void claw_bg_cancel(void* pf, claw_toolparameter* inputs,
                           unsigned int size, char* output, unsigned int limit)
{
    claw_tool_out_clear(output, limit);
    int index = 0;
    if (!claw_tool_param_int(inputs, size, "index", &index) || index < 1) {
        snprintf(output, limit, "missing or invalid 'index'");
        return;
    }

    bg_lock();
    int n = 0;
    for (int i = 0; i < BG_MAX; i++) {
        if (!s_slots[i].active || s_slots[i].pf != pf) continue;
        n++;
        if (n == index) {
            if (s_slots[i].job) s_slots[i].job->cancelled = 1;
            bg_unlock();
            snprintf(output, limit, "cancellation requested for task #%d(might take a while for a new check point to reach)", index);
            return;
        }
    }
    bg_unlock();
    snprintf(output, limit, "no such task #%d", index);
}

/* ------------------------------------------------------------------ */

static const claw_tool tools[] = {
    {
        .name = "bg_ota",
        .description = "Start a background OTA firmware download from a URL. Returns immediately; when it finishes the result is sent to the assistant automatically.",
        .parameters = "{\"type\":\"object\",\"properties\":{"
                      "\"url\":{\"type\":\"string\",\"description\":\"Firmware image URL (https:// by default)\"}},"
                      "\"required\":[\"url\"]}",
        .tool = claw_bg_ota,
    },
    {
        .name = "bg_list",
        .description = "List background tasks started by this profile with their index and state (running/cancelling).",
        .parameters = "{\"type\":\"object\",\"properties\":{}}",
        .tool = claw_bg_list,
    },
    {
        .name = "bg_cancel",
        .description = "Request cancellation of a background task by the index shown in bg_list. Cancellation is cooperative; OTA stops the download.",
        .parameters = "{\"type\":\"object\",\"properties\":{"
                      "\"index\":{\"type\":\"integer\",\"description\":\"1-based index from bg_list\"}},"
                      "\"required\":[\"index\"]}",
        .tool = claw_bg_cancel,
    },
};

static const claw_toolkit tk = {
    .count = sizeof(tools) / sizeof(tools[0]),
    .name = "Background",
    .tools = tools,
};

char toolkit_background_register(void)
{
    bg_lock();      /* 确保互斥锁已初始化 */
    bg_unlock();
    return claw_toolkit_register(&tk);
}
