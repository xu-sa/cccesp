#include "stepper_stepdir.h"

#include <stddef.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_rom_sys.h"

static esp_err_t config_output(int gpio, int level)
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

static int enable_level(const stepper_stepdir_t *dev, bool enabled)
{
    if (dev->enable_active_low) {
        return enabled ? 0 : 1;
    }
    return enabled ? 1 : 0;
}

esp_err_t stepper_stepdir_init(stepper_stepdir_t *dev,
                               const stepper_stepdir_cfg_t *cfg)
{
    if (!dev || !cfg || cfg->step_gpio < 0 || cfg->dir_gpio < 0) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(dev, 0, sizeof(*dev));
    dev->step_gpio = cfg->step_gpio;
    dev->dir_gpio = cfg->dir_gpio;
    dev->enable_gpio = cfg->enable_gpio;
    dev->enable_active_low = cfg->enable_active_low;
    dev->dir_invert = cfg->dir_invert;
    dev->min_pulse_us = cfg->min_pulse_us ? cfg->min_pulse_us : 2;

    esp_err_t err = config_output(dev->step_gpio, 0);
    if (err != ESP_OK) return err;
    err = config_output(dev->dir_gpio, 0);
    if (err != ESP_OK) return err;

    if (dev->enable_gpio >= 0) {
        err = config_output(dev->enable_gpio,
                            enable_level(dev, false));
        if (err != ESP_OK) return err;
        dev->enabled = false;
    } else {
        dev->enabled = true;
    }

    dev->inited = true;
    return ESP_OK;
}

esp_err_t stepper_stepdir_enable(stepper_stepdir_t *dev, bool enabled)
{
    if (!dev || !dev->inited) {
        return ESP_ERR_INVALID_STATE;
    }
    if (dev->enable_gpio >= 0) {
        esp_err_t err = gpio_set_level((gpio_num_t)dev->enable_gpio,
                                       enable_level(dev, enabled));
        if (err != ESP_OK) return err;
    }
    dev->enabled = enabled;
    return ESP_OK;
}

esp_err_t stepper_stepdir_move(stepper_stepdir_t *dev, int32_t steps,
                               uint32_t step_interval_us)
{
    if (!dev || !dev->inited) {
        return ESP_ERR_INVALID_STATE;
    }
    if (steps == 0) {
        return ESP_OK;
    }
    if (step_interval_us < dev->min_pulse_us * 2) {
        return ESP_ERR_INVALID_ARG;
    }

    if (!dev->enabled) {
        esp_err_t err = stepper_stepdir_enable(dev, true);
        if (err != ESP_OK) return err;
    }

    bool forward = steps > 0;
    if (dev->dir_invert) {
        forward = !forward;
    }
    esp_err_t err = gpio_set_level((gpio_num_t)dev->dir_gpio, forward ? 1 : 0);
    if (err != ESP_OK) return err;

    uint32_t count = steps < 0
        ? (uint32_t)(-(int64_t)steps)
        : (uint32_t)steps;
    uint32_t low_us = step_interval_us - dev->min_pulse_us;

    for (uint32_t i = 0; i < count; i++) {
        gpio_set_level((gpio_num_t)dev->step_gpio, 1);
        esp_rom_delay_us(dev->min_pulse_us);
        gpio_set_level((gpio_num_t)dev->step_gpio, 0);
        esp_rom_delay_us(low_us);
    }
    return ESP_OK;
}

esp_err_t stepper_stepdir_deinit(stepper_stepdir_t *dev)
{
    if (!dev) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!dev->inited) {
        return ESP_OK;
    }
    stepper_stepdir_enable(dev, false);
    gpio_reset_pin((gpio_num_t)dev->step_gpio);
    gpio_reset_pin((gpio_num_t)dev->dir_gpio);
    if (dev->enable_gpio >= 0) {
        gpio_reset_pin((gpio_num_t)dev->enable_gpio);
    }
    dev->inited = false;
    return ESP_OK;
}
