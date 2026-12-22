#ifndef DRIVER_STEPPER_4PHASE_H
#define DRIVER_STEPPER_4PHASE_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

typedef enum {
    STEPPER_4PHASE_FULL = 0,
    STEPPER_4PHASE_HALF,
} stepper_4phase_mode_t;

typedef struct {
    int in1_gpio;
    int in2_gpio;
    int in3_gpio;
    int in4_gpio;
    stepper_4phase_mode_t mode;
    uint32_t step_delay_us;   /* 每步相间延时，0 使用默认 2000us */
} stepper_4phase_cfg_t;

typedef struct {
    int gpio[4];
    stepper_4phase_mode_t mode;
    uint32_t step_delay_us;
    int phase;
    bool inited;
} stepper_4phase_t;

esp_err_t stepper_4phase_init(stepper_4phase_t *dev,
                              const stepper_4phase_cfg_t *cfg);

/*
 * 阻塞式转动：delay_us 为 0 时使用初始化时的 step_delay_us。
 * 步进期间阻塞时间约为 |steps| * delay_us。
 */
esp_err_t stepper_4phase_move(stepper_4phase_t *dev, int32_t steps,
                              uint32_t delay_us);
esp_err_t stepper_4phase_release(stepper_4phase_t *dev);
esp_err_t stepper_4phase_deinit(stepper_4phase_t *dev);

#endif /* DRIVER_STEPPER_4PHASE_H */
