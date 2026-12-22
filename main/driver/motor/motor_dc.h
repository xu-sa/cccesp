#ifndef DRIVER_MOTOR_DC_H
#define DRIVER_MOTOR_DC_H

#include <stdbool.h>

#include "esp_err.h"
#include "pwm.h"

typedef enum {
    /* ENA(PWM) + IN1(dir) + IN2(dir)，L298N / TB6612 典型接法 */
    MOTOR_DC_MODE_EN_IN2 = 0,
    /* IN1(PWM) + IN2(PWM)，DRV8833 典型接法 */
    MOTOR_DC_MODE_DUAL_PWM,
    /* PWM + DIR，单路 PWM + 方向脚 */
    MOTOR_DC_MODE_PWM_DIR,
} motor_dc_mode_t;

typedef struct {
    motor_dc_mode_t mode;

    /* 按 mode 填对应引脚；未使用的填 -1 */
    int pwm_gpio;      /* EN_IN2: ENA；PWM_DIR: PWM；DUAL_PWM: 忽略 */
    int in1_gpio;      /* EN_IN2: IN1；PWM_DIR: DIR；DUAL_PWM: IN1(PWM) */
    int in2_gpio;      /* EN_IN2: IN2；DUAL_PWM: IN2(PWM)；PWM_DIR: 忽略 */

    pwm_timer_slot_t timer_slot;  /* 通常为 PWM_TIMER_MOTOR */
    ledc_channel_t ch_a;          /* 对应 pwm_gpio 或 DUAL_PWM 的 in1_gpio */
    ledc_channel_t ch_b;          /* 仅 DUAL_PWM 使用，对应 in2_gpio */

    bool invert;                  /* 方向反转 */
    int max_speed_percent;        /* 0 或 <=0 表示 100，最大 100 */
} motor_dc_cfg_t;

typedef struct {
    motor_dc_mode_t mode;
    pwm_ch_t pwm_a;
    pwm_ch_t pwm_b;
    int dir1_gpio;
    int dir2_gpio;
    bool invert;
    int max_speed_percent;
    int speed;
    bool inited;
} motor_dc_t;

esp_err_t motor_dc_init(motor_dc_t *dev, const motor_dc_cfg_t *cfg);

/* percent: -100..100，符号表示方向；0 等价于 coast */
esp_err_t motor_dc_set_speed(motor_dc_t *dev, int percent);
esp_err_t motor_dc_brake(motor_dc_t *dev);   /* 主动短路刹车 */
esp_err_t motor_dc_coast(motor_dc_t *dev);   /* 断电惰行 */
esp_err_t motor_dc_deinit(motor_dc_t *dev);

#endif /* DRIVER_MOTOR_DC_H */
