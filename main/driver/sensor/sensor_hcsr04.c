#include "sensor_hcsr04.h"

#include <stddef.h>

#include "driver/gpio.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"

#define HCSR04_DEFAULT_TIMEOUT_US 60000

esp_err_t hcsr04_init(hcsr04_t *dev, const hcsr04_cfg_t *cfg)
{
    if (!dev || !cfg ||
        !GPIO_IS_VALID_OUTPUT_GPIO(cfg->trig_gpio) ||
        !GPIO_IS_VALID_GPIO(cfg->echo_gpio)) {
        return ESP_ERR_INVALID_ARG;
    }

    gpio_config_t trig = {
        .pin_bit_mask = 1ULL << cfg->trig_gpio,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t err = gpio_config(&trig);
    if (err != ESP_OK) return err;
    err = gpio_set_level((gpio_num_t)cfg->trig_gpio, 0);
    if (err != ESP_OK) return err;

    gpio_config_t echo = {
        .pin_bit_mask = 1ULL << cfg->echo_gpio,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    err = gpio_config(&echo);
    if (err != ESP_OK) return err;

    dev->trig_gpio = cfg->trig_gpio;
    dev->echo_gpio = cfg->echo_gpio;
    dev->timeout_us = cfg->timeout_us ? cfg->timeout_us
                                      : HCSR04_DEFAULT_TIMEOUT_US;
    dev->inited = true;
    return ESP_OK;
}

esp_err_t hcsr04_read(hcsr04_t *dev, float *distance_cm)
{
    if (!dev || !distance_cm) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!dev->inited) {
        return ESP_ERR_INVALID_STATE;
    }

    gpio_set_level((gpio_num_t)dev->trig_gpio, 0);
    esp_rom_delay_us(2);
    gpio_set_level((gpio_num_t)dev->trig_gpio, 1);
    esp_rom_delay_us(10);
    gpio_set_level((gpio_num_t)dev->trig_gpio, 0);

    int64_t start = esp_timer_get_time();
    while (gpio_get_level((gpio_num_t)dev->echo_gpio) == 0) {
        if ((uint64_t)(esp_timer_get_time() - start) > dev->timeout_us) {
            return ESP_ERR_TIMEOUT;
        }
    }

    int64_t echo_start = esp_timer_get_time();
    while (gpio_get_level((gpio_num_t)dev->echo_gpio) != 0) {
        if ((uint64_t)(esp_timer_get_time() - echo_start) > dev->timeout_us) {
            return ESP_ERR_TIMEOUT;
        }
    }
    int64_t echo_end = esp_timer_get_time();

    uint32_t width_us = (uint32_t)(echo_end - echo_start);
    *distance_cm = (float)width_us * 0.034f / 2.0f;
    return ESP_OK;
}

esp_err_t hcsr04_deinit(hcsr04_t *dev)
{
    if (!dev) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!dev->inited) {
        return ESP_OK;
    }
    gpio_reset_pin((gpio_num_t)dev->trig_gpio);
    gpio_reset_pin((gpio_num_t)dev->echo_gpio);
    dev->inited = false;
    return ESP_OK;
}
