#ifndef DRIVER_GPIO_OUT_H
#define DRIVER_GPIO_OUT_H

#include <stdbool.h>

#include "esp_err.h"

typedef struct {
    int gpio;
    bool active_low;
    bool initial_on;
} gpio_out_cfg_t;

typedef struct {
    int gpio;
    bool active_low;
    bool on;
} gpio_out_t;

esp_err_t gpio_out_init(gpio_out_t *dev, const gpio_out_cfg_t *cfg);
esp_err_t gpio_out_set(gpio_out_t *dev, bool on);
esp_err_t gpio_out_toggle(gpio_out_t *dev);
bool gpio_out_get(const gpio_out_t *dev);
esp_err_t gpio_out_deinit(gpio_out_t *dev);

#endif /* DRIVER_GPIO_OUT_H */
