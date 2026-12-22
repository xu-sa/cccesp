#include "gpio_in.h"

#include <stddef.h>

esp_err_t gpio_in_init(gpio_in_t *dev, const gpio_in_cfg_t *cfg)
{
    if (!dev || !cfg || !GPIO_IS_VALID_GPIO(cfg->gpio)) {
        return ESP_ERR_INVALID_ARG;
    }

    gpio_pullup_t pull_up = GPIO_PULLUP_DISABLE;
    gpio_pulldown_t pull_down = GPIO_PULLDOWN_DISABLE;
    switch (cfg->pull) {
        case GPIO_PULLUP_ONLY:
            pull_up = GPIO_PULLUP_ENABLE;
            break;
        case GPIO_PULLDOWN_ONLY:
            pull_down = GPIO_PULLDOWN_ENABLE;
            break;
        case GPIO_PULLUP_PULLDOWN:
            pull_up = GPIO_PULLUP_ENABLE;
            pull_down = GPIO_PULLDOWN_ENABLE;
            break;
        case GPIO_FLOATING:
        default:
            break;
    }

    gpio_config_t io = {
        .pin_bit_mask = 1ULL << cfg->gpio,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = pull_up,
        .pull_down_en = pull_down,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t err = gpio_config(&io);
    if (err != ESP_OK) {
        return err;
    }

    dev->gpio = cfg->gpio;
    dev->active_low = cfg->active_low;
    return ESP_OK;
}

esp_err_t gpio_in_read(const gpio_in_t *dev, bool *active)
{
    if (!dev || !active) {
        return ESP_ERR_INVALID_ARG;
    }
    int level = gpio_get_level((gpio_num_t)dev->gpio);
    bool pressed = dev->active_low ? (level == 0) : (level != 0);
    *active = pressed;
    return ESP_OK;
}

esp_err_t gpio_in_deinit(gpio_in_t *dev)
{
    if (!dev) {
        return ESP_ERR_INVALID_ARG;
    }
    return gpio_reset_pin((gpio_num_t)dev->gpio);
}
