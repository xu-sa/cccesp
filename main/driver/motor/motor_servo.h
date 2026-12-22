#ifndef DRIVER_MOTOR_SERVO_H
#define DRIVER_MOTOR_SERVO_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "pwm.h"

typedef struct {
    int gpio;
    pwm_timer_slot_t timer_slot;   /* 应使用 PWM_TIMER_SERVO (50 Hz) */
    ledc_channel_t channel;
    uint16_t min_pulse_us;         /* 0 使用默认 500 */
    uint16_t max_pulse_us;         /* 0 使用默认 2500 */
    int min_deg;                   /* 默认 0 */
    int max_deg;                   /* <= min_deg 时使用 180 */
} servo_cfg_t;

typedef struct {
    pwm_ch_t pwm;
    uint16_t min_pulse_us;
    uint16_t max_pulse_us;
    int min_deg;
    int max_deg;
    int angle;
    bool attached;
} servo_t;

esp_err_t servo_init(servo_t *dev, const servo_cfg_t *cfg);
esp_err_t servo_set_angle(servo_t *dev, int degrees);
esp_err_t servo_set_pulse_us(servo_t *dev, uint32_t pulse_us);
esp_err_t servo_detach(servo_t *dev);
esp_err_t servo_deinit(servo_t *dev);

#endif /* DRIVER_MOTOR_SERVO_H */
