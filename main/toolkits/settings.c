#include "settings.h"
#include "common.h"
#include "level.h"

#include <stdio.h>
#include <string.h>

#include "nvs_flash.h"
#include "nvs.h"
#include "esp_err.h"

/*
 * 设置工具组：把键值对持久化到 NVS（固定命名空间 "clawbot"），重启不丢。
 * 保守限制：key <= 15 字符（NVS 上限），value <= 255 字符。
 */
#define SETTINGS_NS      "clawbot"
#define SETTINGS_KEY_MAX 15
#define SETTINGS_VAL_MAX 255

static int key_ok(const char* key, char* output, unsigned int limit)
{
    if (!key || !key[0]) {
        snprintf(output, limit, "missing 'key'");
        return 0;
    }
    if (strlen(key) > SETTINGS_KEY_MAX) {
        snprintf(output, limit, "key too long (max %d chars)", SETTINGS_KEY_MAX);
        return 0;
    }
    return 1;
}

static void claw_settings_get(void* pf, claw_toolparameter* inputs,
                              unsigned int size, char* output, unsigned int limit)
{
    LEVEL_GUARD(pf, "Settings", output, limit);
    (void)pf;
    const char* key = claw_tool_param_str(inputs, size, "key");
    if (!key_ok(key, output, limit))
        return;

    nvs_handle_t h;
    if (nvs_open(SETTINGS_NS, NVS_READONLY, &h) != ESP_OK) {
        snprintf(output, limit, "nvs unavailable");
        return;
    }
    char val[SETTINGS_VAL_MAX + 1];
    size_t len = sizeof(val);
    esp_err_t e = nvs_get_str(h, key, val, &len);
    nvs_close(h);

    if (e == ESP_OK)
        snprintf(output, limit, "%s", val);
    else if (e == ESP_ERR_NVS_NOT_FOUND)
        snprintf(output, limit, "key '%s' not found", key);
    else
        snprintf(output, limit, "nvs error: %s", esp_err_to_name(e));
}

static void claw_settings_set(void* pf, claw_toolparameter* inputs,
                              unsigned int size, char* output, unsigned int limit)
{
    LEVEL_GUARD(pf, "Settings", output, limit);
    (void)pf;
    const char* key = claw_tool_param_str(inputs, size, "key");
    if (!key_ok(key, output, limit))
        return;
    const char* value = claw_tool_param_str(inputs, size, "value");
    if (!value) {
        snprintf(output, limit, "missing 'value'");
        return;
    }
    if (strlen(value) > SETTINGS_VAL_MAX) {
        snprintf(output, limit, "value too long (max %d chars)", SETTINGS_VAL_MAX);
        return;
    }

    nvs_handle_t h;
    if (nvs_open(SETTINGS_NS, NVS_READWRITE, &h) != ESP_OK) {
        snprintf(output, limit, "nvs unavailable");
        return;
    }
    esp_err_t e = nvs_set_str(h, key, value);
    if (e == ESP_OK)
        e = nvs_commit(h);
    nvs_close(h);

    if (e == ESP_OK)
        snprintf(output, limit, "set %s = %s", key, value);
    else
        snprintf(output, limit, "nvs error: %s", esp_err_to_name(e));
}

static void claw_settings_list(void* pf, claw_toolparameter* inputs,
                               unsigned int size, char* output, unsigned int limit)
{
    LEVEL_GUARD(pf, "Settings", output, limit);
    claw_tool_out_clear(output, limit);
    (void)pf; (void)inputs; (void)size;

    nvs_iterator_t it = NULL;
    esp_err_t e = nvs_entry_find("nvs", SETTINGS_NS, NVS_TYPE_ANY, &it);
    if (e != ESP_OK) {
        snprintf(output, limit, "no keys (or nvs unavailable)");
        return;
    }

    int count = 0;
    while (it) {
        nvs_entry_info_t info;
        nvs_entry_info(it, &info);
        claw_tool_cat(output, limit, "%s\n", info.key);
        if (++count >= 64) {
            claw_tool_cat(output, limit, "... (truncated)\n");
            break;
        }
        if (nvs_entry_next(&it) != ESP_OK)
            break;
    }
    nvs_release_iterator(it);
    if (count == 0)
        snprintf(output, limit, "no keys");
}

static void claw_settings_del(void* pf, claw_toolparameter* inputs,
                              unsigned int size, char* output, unsigned int limit)
{
    LEVEL_GUARD(pf, "Settings", output, limit);
    (void)pf;
    const char* key = claw_tool_param_str(inputs, size, "key");
    if (!key_ok(key, output, limit))
        return;

    nvs_handle_t h;
    if (nvs_open(SETTINGS_NS, NVS_READWRITE, &h) != ESP_OK) {
        snprintf(output, limit, "nvs unavailable");
        return;
    }
    esp_err_t e = nvs_erase_key(h, key);
    if (e == ESP_OK)
        e = nvs_commit(h);
    nvs_close(h);

    if (e == ESP_OK)
        snprintf(output, limit, "deleted %s", key);
    else if (e == ESP_ERR_NVS_NOT_FOUND)
        snprintf(output, limit, "key '%s' not found", key);
    else
        snprintf(output, limit, "nvs error: %s", esp_err_to_name(e));
}

/* ------------------------------------------------------------------ */

static const claw_tool tools[] = {
    {
        .name = "nvs_get",
        .description = "Read a persisted string value by key",
        .parameters = "{\"type\":\"object\",\"properties\":{"
                      "\"key\":{\"type\":\"string\",\"description\":\"Setting key (max 15 chars)\"}},"
                      "\"required\":[\"key\"]}",
        .tool = claw_settings_get,
    },
    {
        .name = "nvs_set",
        .description = "Persist a string value under a key (key max 15 chars, value max 255 chars)",
        .parameters = "{\"type\":\"object\",\"properties\":{"
                      "\"key\":{\"type\":\"string\",\"description\":\"Setting key (max 15 chars)\"},"
                      "\"value\":{\"type\":\"string\",\"description\":\"Setting value (max 255 chars)\"}},"
                      "\"required\":[\"key\",\"value\"]}",
        .tool = claw_settings_set,
    },
    {
        .name = "nvs_list",
        .description = "List all persisted setting keys",
        .parameters = "{\"type\":\"object\",\"properties\":{}}",
        .tool = claw_settings_list,
    },
    {
        .name = "nvs_del",
        .description = "Delete a persisted setting by key",
        .parameters = "{\"type\":\"object\",\"properties\":{"
                      "\"key\":{\"type\":\"string\",\"description\":\"Setting key (max 15 chars)\"}},"
                      "\"required\":[\"key\"]}",
        .tool = claw_settings_del,
    },
};

static const claw_toolkit tk = {
    .count = sizeof(tools) / sizeof(tools[0]),
    .name = "Settings",
    .tools = tools,
};

char toolkit_settings_register(void)
{
    return claw_toolkit_register(&tk);
}
