#include "system.h"
#include "common.h"

#include <stdio.h>
#include <string.h>

#include "esp_chip_info.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "driver/gpio.h"

/* ------------------------------------------------------------------ */
/* 保守的 GPIO 白名单                                                 */
/* 排除：strapping(0/3/45/46)、UART0(43/44)、USB(19/20)、               */
/*       flash/PSRAM(26~37)。只允许一般可用引脚，避免误驱动。          */
/* ------------------------------------------------------------------ */
static const int SAFE_PINS[] = {4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14,
                                15, 16, 17, 18, 21, 38, 39, 40, 41,
                                42, 47, 48};

static int pin_allowed(int pin)
{
    for (size_t i = 0; i < sizeof(SAFE_PINS) / sizeof(SAFE_PINS[0]); i++)
        if (SAFE_PINS[i] == pin)
            return 1;
    return 0;
}

/* ------------------------------------------------------------------ */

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

/* ------------------------------------------------------------------ */

static void claw_sys_get_info(void* pf, claw_toolparameter* inputs,
                              unsigned int size, char* output, unsigned int limit)
{
    claw_tool_out_clear(output, limit);
    (void)pf; (void)inputs; (void)size;

    esp_chip_info_t info;
    esp_chip_info(&info);

    claw_tool_cat(output, limit, "chip: %s\n", CONFIG_IDF_TARGET);
    claw_tool_cat(output, limit, "cores: %d\n", info.cores);
    claw_tool_cat(output, limit, "revision: %d\n", (int)info.revision);
    claw_tool_cat(output, limit, "idf: %s\n", esp_get_idf_version());
    claw_tool_cat(output, limit, "uptime: %lld ms\n",
                  (long long)(esp_timer_get_time() / 1000));
    claw_sys_cat_mem(output, limit, "internal ram",
                     MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    claw_sys_cat_mem(output, limit, "psram", MALLOC_CAP_SPIRAM);
}

static void claw_sys_uptime(void* pf, claw_toolparameter* inputs,
                            unsigned int size, char* output, unsigned int limit)
{
    (void)pf; (void)inputs; (void)size;
    snprintf(output, limit, "%lld ms", (long long)(esp_timer_get_time() / 1000));
}

static void claw_sys_heap(void* pf, claw_toolparameter* inputs,
                          unsigned int size, char* output, unsigned int limit)
{
    (void)pf; (void)inputs; (void)size;
    claw_tool_out_clear(output, limit);
    claw_sys_cat_mem(output, limit, "internal ram",
                     MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    claw_sys_cat_mem(output, limit, "psram", MALLOC_CAP_SPIRAM);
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
    (void)pf; (void)inputs; (void)size;

    if (!s_reboot_timer) {
        esp_timer_create_args_t args = {
            .callback = reboot_cb,
            .name = "tool_reboot",
        };
        esp_timer_create(&args, &s_reboot_timer);
    }
    if (s_reboot_timer) {
        esp_timer_start_once(s_reboot_timer, 300000); /* 300 ms */
        snprintf(output, limit, "rebooting in 300 ms...");
    } else {
        snprintf(output, limit, "failed to schedule reboot");
    }
}

// static void claw_sys_gpio_write(void* pf, claw_toolparameter* inputs,
//                                 unsigned int size, char* output, unsigned int limit)
// {
//     (void)pf;
//     int pin = -1, level = -1;
//     if (!claw_tool_param_int(inputs, size, "pin", &pin) || !pin_allowed(pin)) {
//         snprintf(output, limit, "pin missing or not allowed");
//         return;
//     }
//     if (!claw_tool_param_int(inputs, size, "level", &level) ||
//         (level != 0 && level != 1)) {
//         snprintf(output, limit, "level must be 0 or 1");
//         return;
//     }

//     gpio_config_t cfg = {
//         .pin_bit_mask = 1ULL << pin,
//         .mode = GPIO_MODE_OUTPUT,
//         .pull_up_en = GPIO_PULLUP_DISABLE,
//         .pull_down_en = GPIO_PULLDOWN_DISABLE,
//         .intr_type = GPIO_INTR_DISABLE,
//     };
//     if (gpio_config(&cfg) != ESP_OK) {
//         snprintf(output, limit, "gpio%d config failed", pin);
//         return;
//     }
//     gpio_set_level(pin, level);
//     snprintf(output, limit, "gpio%d set to %d", pin, level);
// }

// static void claw_sys_gpio_read(void* pf, claw_toolparameter* inputs,
//                                unsigned int size, char* output, unsigned int limit)
// {
//     (void)pf;
//     int pin = -1;
//     if (!claw_tool_param_int(inputs, size, "pin", &pin) || !pin_allowed(pin)) {
//         snprintf(output, limit, "pin missing or not allowed");
//         return;
//     }

//     gpio_config_t cfg = {
//         .pin_bit_mask = 1ULL << pin,
//         .mode = GPIO_MODE_INPUT,
//         .pull_up_en = GPIO_PULLUP_DISABLE,
//         .pull_down_en = GPIO_PULLDOWN_DISABLE,
//         .intr_type = GPIO_INTR_DISABLE,
//     };
//     if (gpio_config(&cfg) != ESP_OK) {
//         snprintf(output, limit, "gpio%d config failed", pin);
//         return;
//     }
//     snprintf(output, limit, "gpio%d = %d", pin, gpio_get_level(pin));
// }

/* ------------------------------------------------------------------ */

static const claw_tool tools[] = {
    {
        .name = "get_info",
        .description = "Read chip model, cores, IDF version, uptime, internal RAM and PSRAM usage",
        .parameters = "{\"type\":\"object\",\"properties\":{}}",
        .tool = claw_sys_get_info,
    },
    {
        .name = "uptime",
        .description = "Return device uptime in milliseconds",
        .parameters = "{\"type\":\"object\",\"properties\":{}}",
        .tool = claw_sys_uptime,
    },
    {
        .name = "heap",
        .description = "Return free, largest and total bytes of internal RAM and PSRAM",
        .parameters = "{\"type\":\"object\",\"properties\":{}}",
        .tool = claw_sys_heap,
    },
    {
        .name = "reboot",
        .description = "Reboot the ESP32 device after a short delay",
        .parameters = "{\"type\":\"object\",\"properties\":{}}",
        .tool = claw_sys_reboot,
    }
    // {
    //     .name = "gpio_write",
    //     .description = "Set a GPIO pin to high (1) or low (0). Only a safe allowlist of pins is accepted.",
    //     .parameters = "{\"type\":\"object\",\"properties\":{"
    //                   "\"pin\":{\"type\":\"integer\",\"description\":\"GPIO number\"},"
    //                   "\"level\":{\"type\":\"integer\",\"enum\":[0,1],\"description\":\"output level\"}},"
    //                   "\"required\":[\"pin\",\"level\"]}",
    //     .tool = claw_sys_gpio_write,
    // },
    // {
    //     .name = "gpio_read",
    //     .description = "Read the digital level (0/1) of a GPIO pin. Only a safe allowlist of pins is accepted.",
    //     .parameters = "{\"type\":\"object\",\"properties\":{"
    //                   "\"pin\":{\"type\":\"integer\",\"description\":\"GPIO number\"}},"
    //                   "\"required\":[\"pin\"]}",
    //     .tool = claw_sys_gpio_read,
    // },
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
