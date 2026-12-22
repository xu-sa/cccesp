#include "motor_servo.h"

#include <stddef.h>

esp_err_t servo_init(servo_t *dev, const servo_cfg_t *cfg)
{
    if (!dev || !cfg) {
        return ESP_ERR_INVALID_ARG;
    }
    if (cfg->timer_slot != PWM_TIMER_SERVO) {
        return ESP_ERR_INVALID_ARG;
    }

    dev->min_pulse_us = cfg->min_pulse_us ? cfg->min_pulse_us : 500;
    dev->max_pulse_us = cfg->max_pulse_us ? cfg->max_pulse_us : 2500;
    dev->min_deg = cfg->min_deg;
    dev->max_deg = (cfg->max_deg > cfg->min_deg) ? cfg->max_deg : 180;
    if (dev->max_pulse_us <= dev->min_pulse_us) {
        return ESP_ERR_INVALID_ARG;
    }

    pwm_ch_cfg_t pcfg = {
        .timer_slot = cfg->timer_slot,
        .channel = cfg->channel,
        .gpio = cfg->gpio,
    };
    esp_err_t err = pwm_ch_init(&dev->pwm, &pcfg);
    if (err != ESP_OK) {
        return err;
    }

    dev->angle = dev->min_deg;
    dev->attached = false;
    return ESP_OK;
}

esp_err_t servo_set_pulse_us(servo_t *dev, uint32_t pulse_us)
{
    if (!dev) {
        return ESP_ERR_INVALID_ARG;
    }
    if (pulse_us < dev->min_pulse_us || pulse_us > dev->max_pulse_us) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = pwm_ch_set_pulse_us(&dev->pwm, pulse_us);
    if (err == ESP_OK) {
        dev->attached = true;
    }
    return err;
}

esp_err_t servo_set_angle(servo_t *dev, int degrees)
{
    if (!dev) {
        return ESP_ERR_INVALID_ARG;
    }
    if (degrees < dev->min_deg || degrees > dev->max_deg) {
        return ESP_ERR_INVALID_ARG;
    }
    int deg_span = dev->max_deg - dev->min_deg;
    uint32_t pulse_span = (uint32_t)(dev->max_pulse_us - dev->min_pulse_us);
    uint32_t pulse = dev->min_pulse_us +
        (uint32_t)(((int64_t)(degrees - dev->min_deg) * pulse_span +
                    deg_span / 2) / deg_span);
    esp_err_t err = servo_set_pulse_us(dev, pulse);
    if (err == ESP_OK) {
        dev->angle = degrees;
    }
    return err;
}

esp_err_t servo_detach(servo_t *dev)
{
    if (!dev) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = pwm_ch_stop(&dev->pwm);
    if (err == ESP_OK) {
        dev->attached = false;
    }
    return err;
}

esp_err_t servo_deinit(servo_t *dev)
{
    if (!dev) {
        return ESP_ERR_INVALID_ARG;
    }
    dev->attached = false;
    return pwm_ch_deinit(&dev->pwm);
}
