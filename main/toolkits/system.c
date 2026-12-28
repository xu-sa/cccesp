#include "system.h"
#include "common.h"
#include "level.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "sdkconfig.h"
#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_heap_caps.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "ota.h"

/* 按 caps 输出一行内存统计；该区域不存在（如未启用 PSRAM）时输出 "<label>: none" */
static void claw_sys_cat_mem(char* output, unsigned int limit,
                             const char* label, uint32_t caps)
{
    size_t total = heap_caps_get_total_size(caps);
    if (total == 0) {
        claw_tool_cat(output, limit, "%s: none\n", label);
        return;
    }
    claw_tool_cat(output, limit,
                  "%s: free %u bytes, largest %u bytes, total %u bytes\n",
                  label,
                  (unsigned)heap_caps_get_free_size(caps),
                  (unsigned)heap_caps_get_largest_free_block(caps),
                  (unsigned)total);
}

/* 输出存在的 OTA app 分区（当前为 ota_0 / ota_1）里的固件描述 */
static void claw_sys_cat_ota_firmware(char* output, unsigned int limit,
                                      const esp_partition_t* running)
{
    for (esp_partition_subtype_t subtype = ESP_PARTITION_SUBTYPE_APP_OTA_MIN;
         subtype < ESP_PARTITION_SUBTYPE_APP_OTA_MAX; subtype++) {
        const esp_partition_t* p = esp_partition_find_first(
            ESP_PARTITION_TYPE_APP, subtype, NULL);
        if (!p) continue;

        esp_app_desc_t desc;
        if (esp_ota_get_partition_description(p, &desc) != ESP_OK)
            continue;

        claw_tool_cat(output, limit, "  %s: %s %s%s\n",
                      p->label, desc.project_name, desc.version,
                      (p == running) ? " [running]" : "");
    }
}

unsigned int system_info_text(char* output, unsigned int limit)
{
    if (!output || limit == 0) return 0;
    claw_tool_out_clear(output, limit);

    esp_chip_info_t info;
    esp_chip_info(&info);
    const esp_app_desc_t* app = esp_app_get_description();
    const esp_partition_t* part = esp_ota_get_running_partition();

    claw_tool_cat(output, limit, "chip: %s\n", CONFIG_IDF_TARGET);
    claw_tool_cat(output, limit, "cores: %d\n", info.cores);
    claw_tool_cat(output, limit, "revision: %d\n", (int)info.revision);
    claw_tool_cat(output, limit, "idf: %s\n", esp_get_idf_version());
    if (app) {
        claw_tool_cat(output, limit, "app: %s %s\n", app->project_name, app->version);
        claw_tool_cat(output, limit, "built: %s %s (idf %s)\n",
                      app->date, app->time, app->idf_ver);
    }
    if (part) {
        claw_tool_cat(output, limit, "partition: %s @ 0x%08x (%u bytes)\n",
                      part->label, (unsigned)part->address, (unsigned)part->size);
    }
    claw_tool_cat(output, limit, "firmware slots:\n");
    claw_sys_cat_ota_firmware(output, limit, part);
    claw_tool_cat(output, limit, "uptime: %lld ms\n",
                  (long long)(esp_timer_get_time() / 1000));
    claw_sys_cat_mem(output, limit, "internal ram",
                     MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    claw_sys_cat_mem(output, limit, "psram", MALLOC_CAP_SPIRAM);
    return (unsigned int)strlen(output);
}

static void claw_sys_get_info(void* pf, claw_toolparameter* inputs,
                              unsigned int size, char* output, unsigned int limit)
{
    LEVEL_GUARD(pf, "System", output, limit);
    (void)pf; (void)inputs; (void)size;
    system_info_text(output, limit);
}

/* 返回本地日期时间（时区由 CONFIG_CLAWBOT_TIMEZONE 设置，依赖 SNTP 同步） */
static void claw_sys_local_time(void* pf, claw_toolparameter* inputs,
                                unsigned int size, char* output, unsigned int limit)
{
    LEVEL_GUARD(pf, "System", output, limit);
    claw_tool_out_clear(output, limit);
    (void)pf; (void)inputs; (void)size;

    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    if (tm.tm_year + 1900 < 2024) {     /* SNTP 未同步时系统时间接近 1970 */
        snprintf(output, limit, "time not synced yet (waiting for SNTP)");
        return;
    }
    char buf[64];
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S %A", &tm);
    snprintf(output, limit, "%s\ntimezone: %s\nepoch: %lld",
             buf, CONFIG_CLAWBOT_TIMEZONE, (long long)now);
}

/* 重启通过定时器延迟触发，保证工具输出先被送回给 LLM */
static esp_timer_handle_t s_reboot_timer = NULL;
static void reboot_cb(void* arg)
{
    (void)arg;
    esp_restart();
}

static void claw_sys_reboot(void* pf, claw_toolparameter* inputs,
                            unsigned int size, char* output, unsigned int limit)
{
    LEVEL_GUARD(pf, "System", output, limit);
    (void)pf; (void)inputs; (void)size;

    if (!s_reboot_timer) {
        esp_timer_create_args_t args = {
            .callback = reboot_cb,
            .name = "tool_reboot",
        };
        esp_timer_create(&args, &s_reboot_timer);
    }
    if (s_reboot_timer) {
        esp_timer_start_once(s_reboot_timer, 1000000);
        snprintf(output, limit, "rebooting in 10s...");
    } else {
        snprintf(output, limit, "failed to schedule reboot");
    }
}

static void claw_sys_ota_switch(void* pf, claw_toolparameter* inputs,
                                unsigned int size, char* output, unsigned int limit)
{
    LEVEL_GUARD(pf, "System", output, limit);
    (void)pf; (void)inputs; (void)size;

    esp_err_t err = ota_switch_boot_partition();
    if (err == ESP_OK) {
        const esp_partition_t* p = esp_ota_get_boot_partition();
        snprintf(output, limit,
                 "next boot partition set to %s; call reboot to apply",
                 p ? p->label : "(unknown)");
    } else {
        snprintf(output, limit, "switch boot partition failed: %s",
                 esp_err_to_name(err));
    }
}

/* OTA 工具设计上是阻塞的：直接同步下载/写入并返回结果（不拆后台任务） */
static void claw_sys_ota(void* pf, claw_toolparameter* inputs,
                         unsigned int size, char* output, unsigned int limit)
{
    LEVEL_GUARD(pf, "System", output, limit);
    claw_tool_out_clear(output, limit);
    const char* url = claw_tool_param_str(inputs, size, "url");
    char msg[256];
    msg[0] = '\0';
    esp_err_t err = ota_download(url, NULL, msg, sizeof(msg));
    if (msg[0])
        snprintf(output, limit, "%s", msg);
    else if (err == ESP_OK)
        snprintf(output, limit, "OTA download finished; reboot to apply");
    else
        snprintf(output, limit, "OTA failed: %s", esp_err_to_name(err));
}

static const claw_tool tools[] = {
    {
        .name = "get_info",
        .description = "Read chip model, cores, IDF version, running app name/version, build date, running partition, existing OTA firmware slots (ota_0/ota_1) descriptions with a running marker, uptime, internal RAM and PSRAM usage",
        .parameters = "{\"type\":\"object\",\"properties\":{}}",
        .tool = claw_sys_get_info,
    },
    {
        .name = "local_time",
        .description = "Get the current local date and time (year, month, day, hour, minute, second, weekday) "
                       "in the device's configured timezone. Use this whenever you need today's date or current time. "
                       "Requires SNTP sync; returns 'time not synced yet' if the clock has not synced.",
        .parameters = "{\"type\":\"object\",\"properties\":{}}",
        .tool = claw_sys_local_time,
    },
    {
        .name = "reboot",
        .description = "Reboot the ESP32 device after a short delay",
        .parameters = "{\"type\":\"object\",\"properties\":{}}",
        .tool = claw_sys_reboot,
    },
    {
        .name = "ota_switch",
        .description = "Set the next boot partition to the other OTA firmware without rebooting. "
                       "Does not compare project name or version. Call reboot to apply.",
        .parameters = "{\"type\":\"object\",\"properties\":{}}",
        .tool = claw_sys_ota_switch,
    },
    {
        .name = "ota",
        .description = "Download and flash a firmware image from a URL. This is a BLOCKING call: it does not return "
                       "until the download finishes. WARNING: do NOT run this function directly unless the user "
                       "explicitly asks for a firmware update.",
        .parameters = "{\"type\":\"object\",\"properties\":{"
                      "\"url\":{\"type\":\"string\",\"description\":\"Firmware image URL (https:// by default)\"}},"
                      "\"required\":[\"url\"]}",
        .tool = claw_sys_ota,
    },
};

static const claw_toolkit tk = {
    .count = sizeof(tools) / sizeof(tools[0]),
    .name = "System",
    .tools = tools,
};

char toolkit_system_register(void)
{
    return claw_toolkit_register(&tk);
}
