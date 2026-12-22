#ifndef DRIVER_STEPPER_STEPDIR_H
#define DRIVER_STEPPER_STEPDIR_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

typedef struct {
    int step_gpio;
    int dir_gpio;
    int enable_gpio;           /* -1 表示不控制使能脚 */
    bool enable_active_low;    /* 常见驱动器 EN 低有效 */
    bool dir_invert;           /* 方向接反时置 true */
    uint32_t min_pulse_us;     /* STEP 最小脉宽，0 使用默认 2us */
} stepper_stepdir_cfg_t;

typedef struct {
    int step_gpio;
    int dir_gpio;
    int enable_gpio;
    bool enable_active_low;
    bool dir_invert;
    uint32_t min_pulse_us;
    bool enabled;
    bool inited;
} stepper_stepdir_t;

esp_err_t stepper_stepdir_init(stepper_stepdir_t *dev,
                               const stepper_stepdir_cfg_t *cfg);
esp_err_t stepper_stepdir_enable(stepper_stepdir_t *dev, bool enabled);

/*
 * 阻塞式发步进脉冲，总时间约为 |steps| * step_interval_us。
 * step_interval_us 必须 >= 2 * min_pulse_us。
 */
esp_err_t stepper_stepdir_move(stepper_stepdir_t *dev, int32_t steps,
                               uint32_t step_interval_us);
esp_err_t stepper_stepdir_deinit(stepper_stepdir_t *dev);

#endif /* DRIVER_STEPPER_STEPDIR_H */
