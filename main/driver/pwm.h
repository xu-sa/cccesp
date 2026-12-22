#ifndef DRIVER_PWM_H
#define DRIVER_PWM_H

/*
 * LEDC 资源管理。
 * timer 频率/分辨率在 pwm_timers_init() 中统一配置，驱动不再各自调用
 * ledc_timer_config，避免同一定时器被不同频率覆盖。
 */

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "driver/ledc.h"

typedef enum {
    PWM_TIMER_SERVO = 0,   /* 50 Hz, 14-bit */
    PWM_TIMER_MOTOR,       /* 20 kHz, 10-bit */
    PWM_TIMER_COUNT
} pwm_timer_slot_t;

typedef struct {
    pwm_timer_slot_t timer_slot;
    ledc_channel_t channel;
    int gpio;
} pwm_ch_cfg_t;

typedef struct {
    ledc_channel_t channel;
    int gpio;
    uint32_t freq_hz;
    uint32_t max_duty;
    bool inited;
} pwm_ch_t;

/* 配置所有固定的 LEDC timer 槽位；幂等 */
esp_err_t pwm_timers_init(void);

/* 配置一个 LEDC channel；同 channel 重复占用会返回 ESP_ERR_INVALID_ARG */
esp_err_t pwm_ch_init(pwm_ch_t *ch, const pwm_ch_cfg_t *cfg);
esp_err_t pwm_ch_set_duty(pwm_ch_t *ch, uint32_t duty);
esp_err_t pwm_ch_set_percent(pwm_ch_t *ch, float percent);
esp_err_t pwm_ch_set_pulse_us(pwm_ch_t *ch, uint32_t pulse_us);
esp_err_t pwm_ch_stop(pwm_ch_t *ch);
esp_err_t pwm_ch_deinit(pwm_ch_t *ch);

#endif /* DRIVER_PWM_H */
