#include "stepper_4phase.h"

#include <stddef.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_rom_sys.h"

static const uint8_t s_full_seq[] = { 0x03, 0x06, 0x0C, 0x09 };
static const uint8_t s_half_seq[] = { 0x01, 0x03, 0x02, 0x06,
                                      0x04, 0x0C, 0x08, 0x09 };

static esp_err_t config_output(int gpio)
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
        err = gpio_set_level((gpio_num_t)gpio, 0);
    }
    return err;
}

static void apply_phase(stepper_4phase_t *dev, uint8_t bits)
{
    for (int i = 0; i < 4; i++) {
        gpio_set_level((gpio_num_t)dev->gpio[i], (bits >> i) & 1);
    }
}

esp_err_t stepper_4phase_init(stepper_4phase_t *dev,
                              const stepper_4phase_cfg_t *cfg)
{
    if (!dev || !cfg) {
        return ESP_ERR_INVALID_ARG;
    }
    int pins[4] = { cfg->in1_gpio, cfg->in2_gpio, cfg->in3_gpio, cfg->in4_gpio };
    memset(dev, 0, sizeof(*dev));
    dev->mode = cfg->mode;
    dev->step_delay_us = cfg->step_delay_us ? cfg->step_delay_us : 2000;
    dev->phase = 0;

    for (int i = 0; i < 4; i++) {
        dev->gpio[i] = pins[i];
        esp_err_t err = config_output(pins[i]);
        if (err != ESP_OK) {
            for (int j = 0; j < i; j++) {
                gpio_reset_pin((gpio_num_t)dev->gpio[j]);
            }
            return err;
        }
    }
    dev->inited = true;
    return ESP_OK;
}

esp_err_t stepper_4phase_move(stepper_4phase_t *dev, int32_t steps,
                              uint32_t delay_us)
{
    if (!dev || !dev->inited) {
        return ESP_ERR_INVALID_STATE;
    }
    if (steps == 0) {
        return ESP_OK;
    }
    if (delay_us == 0) {
        delay_us = dev->step_delay_us;
    }

    const uint8_t *seq = (dev->mode == STEPPER_4PHASE_HALF) ? s_half_seq : s_full_seq;
    int seq_len = (dev->mode == STEPPER_4PHASE_HALF) ? 8 : 4;
    int dir = steps > 0 ? 1 : -1;
    uint32_t count = steps < 0
        ? (uint32_t)(-(int64_t)steps)
        : (uint32_t)steps;

    for (uint32_t i = 0; i < count; i++) {
        dev->phase = (dev->phase + dir + seq_len) % seq_len;
        apply_phase(dev, seq[dev->phase]);
        esp_rom_delay_us(delay_us);
    }
    return ESP_OK;
}

esp_err_t stepper_4phase_release(stepper_4phase_t *dev)
{
    if (!dev || !dev->inited) {
        return ESP_ERR_INVALID_STATE;
    }
    apply_phase(dev, 0);
    dev->phase = 0;
    return ESP_OK;
}

esp_err_t stepper_4phase_deinit(stepper_4phase_t *dev)
{
    if (!dev) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!dev->inited) {
        return ESP_OK;
    }
    apply_phase(dev, 0);
    for (int i = 0; i < 4; i++) {
        gpio_reset_pin((gpio_num_t)dev->gpio[i]);
    }
    dev->inited = false;
    return ESP_OK;
}
