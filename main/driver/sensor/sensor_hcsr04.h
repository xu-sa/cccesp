#ifndef DRIVER_SENSOR_HCSR04_H
#define DRIVER_SENSOR_HCSR04_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

typedef struct {
    int trig_gpio;
    int echo_gpio;
    uint32_t timeout_us;   /* 0 使用默认 60000us */
} hcsr04_cfg_t;

typedef struct {
    int trig_gpio;
    int echo_gpio;
    uint32_t timeout_us;
    bool inited;
} hcsr04_t;

esp_err_t hcsr04_init(hcsr04_t *dev, const hcsr04_cfg_t *cfg);

/* 阻塞式测距，最长约 timeout_us；超时返回 ESP_ERR_TIMEOUT */
esp_err_t hcsr04_read(hcsr04_t *dev, float *distance_cm);
esp_err_t hcsr04_deinit(hcsr04_t *dev);

#endif /* DRIVER_SENSOR_HCSR04_H */
