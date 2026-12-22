#ifndef DRIVER_GPIO_IN_H
#define DRIVER_GPIO_IN_H

#include <stdbool.h>

#include "esp_err.h"
#include "driver/gpio.h"

typedef struct {
    int gpio;
    bool active_low;
    gpio_pull_mode_t pull;
} gpio_in_cfg_t;

typedef struct {
    int gpio;
    bool active_low;
} gpio_in_t;

esp_err_t gpio_in_init(gpio_in_t *dev, const gpio_in_cfg_t *cfg);

/* 读取逻辑状态：active=true 表示按键按下/开关触发 */
esp_err_t gpio_in_read(const gpio_in_t *dev, bool *active);
esp_err_t gpio_in_deinit(gpio_in_t *dev);

#endif /* DRIVER_GPIO_IN_H */
