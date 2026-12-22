#include "motor_dc.h"

#include <stddef.h>
#include <string.h>

#include "driver/gpio.h"

static esp_err_t config_dir_output(int gpio, int level)
{
    if (gpio < 0 || !GPIO_IS_VALID_OUTPUT_GPIO(gpio)) {
        return ESP_ERR_INVALID_ARG;
    }
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << gpio,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t err = gpio_config(&io);
    if (err == ESP_OK) {
        err = gpio_set_level((gpio_num_t)gpio, level);
    }
    return err;
}

static esp_err_t init_pwm_ch(pwm_ch_t *ch, pwm_timer_slot_t slot,
                             ledc_channel_t channel, int gpio)
{
    pwm_ch_cfg_t cfg = {
        .timer_slot = slot,
        .channel = channel,
        .gpio = gpio,
    };
    return pwm_ch_init(ch, &cfg);
}

static void reset_direction_pins(motor_dc_t *dev)
{
    if (dev->mode == MOTOR_DC_MODE_EN_IN2) {
        if (dev->dir1_gpio >= 0) gpio_reset_pin((gpio_num_t)dev->dir1_gpio);
        if (dev->dir2_gpio >= 0) gpio_reset_pin((gpio_num_t)dev->dir2_gpio);
    } else if (dev->mode == MOTOR_DC_MODE_PWM_DIR) {
        if (dev->dir1_gpio >= 0) gpio_reset_pin((gpio_num_t)dev->dir1_gpio);
    }
}

static void cleanup_partial(motor_dc_t *dev)
{
    if (dev->pwm_a.inited) pwm_ch_deinit(&dev->pwm_a);
    if (dev->pwm_b.inited) pwm_ch_deinit(&dev->pwm_b);
    reset_direction_pins(dev);
    dev->inited = false;
}

esp_err_t motor_dc_init(motor_dc_t *dev, const motor_dc_cfg_t *cfg)
{
    if (!dev || !cfg) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(dev, 0, sizeof(*dev));
    dev->mode = cfg->mode;
    dev->dir1_gpio = -1;
    dev->dir2_gpio = -1;
    dev->invert = cfg->invert;
    int max_pct = cfg->max_speed_percent > 0 ? cfg->max_speed_percent : 100;
    if (max_pct > 100) max_pct = 100;
    dev->max_speed_percent = max_pct;

    esp_err_t err = ESP_OK;

    switch (cfg->mode) {
        case MOTOR_DC_MODE_EN_IN2: {
            if (cfg->pwm_gpio < 0 || cfg->in1_gpio < 0 || cfg->in2_gpio < 0) {
                return ESP_ERR_INVALID_ARG;
            }
            dev->dir1_gpio = cfg->in1_gpio;
            dev->dir2_gpio = cfg->in2_gpio;
            err = init_pwm_ch(&dev->pwm_a, cfg->timer_slot,
                              cfg->ch_a, cfg->pwm_gpio);
            if (err != ESP_OK) break;
            err = config_dir_output(dev->dir1_gpio, 0);
            if (err != ESP_OK) break;
            err = config_dir_output(dev->dir2_gpio, 0);
            break;
        }
        case MOTOR_DC_MODE_DUAL_PWM: {
            if (cfg->in1_gpio < 0 || cfg->in2_gpio < 0) {
                return ESP_ERR_INVALID_ARG;
            }
            err = init_pwm_ch(&dev->pwm_a, cfg->timer_slot,
                              cfg->ch_a, cfg->in1_gpio);
            if (err != ESP_OK) break;
            err = init_pwm_ch(&dev->pwm_b, cfg->timer_slot,
                              cfg->ch_b, cfg->in2_gpio);
            break;
        }
        case MOTOR_DC_MODE_PWM_DIR: {
            if (cfg->pwm_gpio < 0 || cfg->in1_gpio < 0) {
                return ESP_ERR_INVALID_ARG;
            }
            dev->dir1_gpio = cfg->in1_gpio;
            err = init_pwm_ch(&dev->pwm_a, cfg->timer_slot,
                              cfg->ch_a, cfg->pwm_gpio);
            if (err != ESP_OK) break;
            err = config_dir_output(dev->dir1_gpio, 0);
            break;
        }
        default:
            return ESP_ERR_INVALID_ARG;
    }

    if (err != ESP_OK) {
        cleanup_partial(dev);
        return err;
    }

    dev->inited = true;
    dev->speed = 0;
    return motor_dc_coast(dev);
}

static esp_err_t apply_direction(motor_dc_t *dev, bool forward, int magnitude)
{
    esp_err_t err = ESP_OK;
    switch (dev->mode) {
        case MOTOR_DC_MODE_EN_IN2:
            err = gpio_set_level((gpio_num_t)dev->dir1_gpio, forward ? 1 : 0);
            if (err == ESP_OK) {
                err = gpio_set_level((gpio_num_t)dev->dir2_gpio, forward ? 0 : 1);
            }
            if (err == ESP_OK) {
                err = pwm_ch_set_percent(&dev->pwm_a, (float)magnitude);
            }
            break;
        case MOTOR_DC_MODE_DUAL_PWM:
            err = pwm_ch_set_percent(&dev->pwm_a, forward ? (float)magnitude : 0.0f);
            if (err == ESP_OK) {
                err = pwm_ch_set_percent(&dev->pwm_b, forward ? 0.0f : (float)magnitude);
            }
            break;
        case MOTOR_DC_MODE_PWM_DIR:
            err = gpio_set_level((gpio_num_t)dev->dir1_gpio, forward ? 1 : 0);
            if (err == ESP_OK) {
                err = pwm_ch_set_percent(&dev->pwm_a, (float)magnitude);
            }
            break;
    }
    return err;
}

esp_err_t motor_dc_set_speed(motor_dc_t *dev, int percent)
{
    if (!dev || !dev->inited) {
        return ESP_ERR_INVALID_STATE;
    }
    if (percent > dev->max_speed_percent) percent = dev->max_speed_percent;
    if (percent < -dev->max_speed_percent) percent = -dev->max_speed_percent;

    if (percent == 0) {
        dev->speed = 0;
        return motor_dc_coast(dev);
    }

    bool forward = percent > 0;
    if (dev->invert) {
        forward = !forward;
    }
    int magnitude = percent < 0 ? -percent : percent;

    esp_err_t err = apply_direction(dev, forward, magnitude);
    if (err == ESP_OK) {
        dev->speed = percent;
    }
    return err;
}

esp_err_t motor_dc_coast(motor_dc_t *dev)
{
    if (!dev || !dev->inited) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = pwm_ch_stop(&dev->pwm_a);
    if (err == ESP_OK && dev->mode == MOTOR_DC_MODE_DUAL_PWM &&
        dev->pwm_b.inited) {
        err = pwm_ch_stop(&dev->pwm_b);
    }
    if (err == ESP_OK && dev->mode == MOTOR_DC_MODE_EN_IN2) {
        err = gpio_set_level((gpio_num_t)dev->dir1_gpio, 0);
        if (err == ESP_OK) {
            err = gpio_set_level((gpio_num_t)dev->dir2_gpio, 0);
        }
    }
    if (err == ESP_OK) {
        dev->speed = 0;
    }
    return err;
}

esp_err_t motor_dc_brake(motor_dc_t *dev)
{
    if (!dev || !dev->inited) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = ESP_OK;
    switch (dev->mode) {
        case MOTOR_DC_MODE_EN_IN2:
            /* 两输入同高 + ENA 高 → H 桥下管短路制动 */
            err = gpio_set_level((gpio_num_t)dev->dir1_gpio, 1);
            if (err == ESP_OK) {
                err = gpio_set_level((gpio_num_t)dev->dir2_gpio, 1);
            }
            if (err == ESP_OK) {
                err = pwm_ch_set_percent(&dev->pwm_a, 100.0f);
            }
            break;
        case MOTOR_DC_MODE_DUAL_PWM:
            err = pwm_ch_set_percent(&dev->pwm_a, 100.0f);
            if (err == ESP_OK) {
                err = pwm_ch_set_percent(&dev->pwm_b, 100.0f);
            }
            break;
        case MOTOR_DC_MODE_PWM_DIR:
            /* PWM+DIR 驱动无法主动短路刹车，退化为断电 */
            err = pwm_ch_stop(&dev->pwm_a);
            break;
    }
    if (err == ESP_OK) {
        dev->speed = 0;
    }
    return err;
}

esp_err_t motor_dc_deinit(motor_dc_t *dev)
{
    if (!dev) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!dev->inited) {
        return ESP_OK;
    }
    motor_dc_coast(dev);
    cleanup_partial(dev);
    return ESP_OK;
}
