#include "gpio_out.h"

#include <stddef.h>

#include "driver/gpio.h"

static int logical_to_level(const gpio_out_t *dev, bool on)
{
    bool level = dev->active_low ? !on : on;
    return level ? 1 : 0;
}

esp_err_t gpio_out_init(gpio_out_t *dev, const gpio_out_cfg_t *cfg)
{
    if (!dev || !cfg || !GPIO_IS_VALID_OUTPUT_GPIO(cfg->gpio)) {
        return ESP_ERR_INVALID_ARG;
    }

    gpio_config_t io = {
        .pin_bit_mask = 1ULL << cfg->gpio,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t err = gpio_config(&io);
    if (err != ESP_OK) {
        return err;
    }

    dev->gpio = cfg->gpio;
    dev->active_low = cfg->active_low;
    dev->on = cfg->initial_on;

    /* 先写输出寄存器再使能输出，避免上电瞬间出现错误电平 */
    err = gpio_set_level((gpio_num_t)dev->gpio, logical_to_level(dev, dev->on));
    if (err != ESP_OK) {
        return err;
    }
    return gpio_set_direction((gpio_num_t)dev->gpio, GPIO_MODE_OUTPUT);
}

esp_err_t gpio_out_set(gpio_out_t *dev, bool on)
{
    if (!dev) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = gpio_set_level((gpio_num_t)dev->gpio, logical_to_level(dev, on));
    if (err == ESP_OK) {
        dev->on = on;
    }
    return err;
}

esp_err_t gpio_out_toggle(gpio_out_t *dev)
{
    if (!dev) {
        return ESP_ERR_INVALID_ARG;
    }
    return gpio_out_set(dev, !dev->on);
}

bool gpio_out_get(const gpio_out_t *dev)
{
    return dev ? dev->on : false;
}

esp_err_t gpio_out_deinit(gpio_out_t *dev)
{
    if (!dev) {
        return ESP_ERR_INVALID_ARG;
    }
    return gpio_reset_pin((gpio_num_t)dev->gpio);
}
