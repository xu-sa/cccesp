#include "pwm.h"

#include "board_config.h"
#include "driver/gpio.h"
#include "esp_log.h"

static const char *TAG = "pwm";

typedef struct {
    ledc_timer_bit_t bits;
    uint32_t freq_hz;
} pwm_timer_def_t;

static const pwm_timer_def_t s_timers[PWM_TIMER_COUNT] = {
    [PWM_TIMER_SERVO] = {
        .bits = (ledc_timer_bit_t)BOARD_PWM_SERVO_RES_BITS,
        .freq_hz = BOARD_PWM_SERVO_FREQ_HZ,
    },
    [PWM_TIMER_MOTOR] = {
        .bits = (ledc_timer_bit_t)BOARD_PWM_MOTOR_RES_BITS,
        .freq_hz = BOARD_PWM_MOTOR_FREQ_HZ,
    },
};

static bool s_timers_inited;
static uint32_t s_channel_used;

esp_err_t pwm_timers_init(void)
{
    if (s_timers_inited) {
        return ESP_OK;
    }
    for (int i = 0; i < PWM_TIMER_COUNT; i++) {
        ledc_timer_config_t cfg = {
            .speed_mode = LEDC_LOW_SPEED_MODE,
            .duty_resolution = s_timers[i].bits,
            .timer_num = (ledc_timer_t)i,
            .freq_hz = s_timers[i].freq_hz,
            .clk_cfg = LEDC_AUTO_CLK,
            .deconfigure = false,
        };
        esp_err_t err = ledc_timer_config(&cfg);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "timer %d config failed: %s", i, esp_err_to_name(err));
            return err;
        }
    }
    s_timers_inited = true;
    return ESP_OK;
}

static uint32_t timer_max_duty(pwm_timer_slot_t slot)
{
    return (1u << (unsigned)s_timers[slot].bits) - 1u;
}

esp_err_t pwm_ch_init(pwm_ch_t *ch, const pwm_ch_cfg_t *cfg)
{
    if (!ch || !cfg) {
        return ESP_ERR_INVALID_ARG;
    }
    ch->inited = false;

    if (cfg->timer_slot < 0 || cfg->timer_slot >= PWM_TIMER_COUNT ||
        cfg->channel < LEDC_CHANNEL_0 || cfg->channel >= LEDC_CHANNEL_MAX ||
        !GPIO_IS_VALID_OUTPUT_GPIO(cfg->gpio)) {
        return ESP_ERR_INVALID_ARG;
    }

    if (!s_timers_inited) {
        esp_err_t err = pwm_timers_init();
        if (err != ESP_OK) return err;
    }

    uint32_t bit = 1u << (unsigned)cfg->channel;
    if (s_channel_used & bit) {
        ESP_LOGW(TAG, "LEDC channel %d already in use", (int)cfg->channel);
        return ESP_ERR_INVALID_ARG;
    }

    ledc_channel_config_t ccfg = {
        .gpio_num = cfg->gpio,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = cfg->channel,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = (ledc_timer_t)cfg->timer_slot,
        .duty = 0,
        .hpoint = 0,
        .sleep_mode = LEDC_SLEEP_MODE_NO_ALIVE_NO_PD,
        .flags.output_invert = 0,
    };
    esp_err_t err = ledc_channel_config(&ccfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "channel %d config failed: %s", (int)cfg->channel,
                 esp_err_to_name(err));
        return err;
    }

    s_channel_used |= bit;
    ch->channel = cfg->channel;
    ch->gpio = cfg->gpio;
    ch->freq_hz = s_timers[cfg->timer_slot].freq_hz;
    ch->max_duty = timer_max_duty(cfg->timer_slot);
    ch->inited = true;
    return ESP_OK;
}

esp_err_t pwm_ch_set_duty(pwm_ch_t *ch, uint32_t duty)
{
    if (!ch || !ch->inited) {
        return ESP_ERR_INVALID_STATE;
    }
    if (duty > ch->max_duty) {
        duty = ch->max_duty;
    }
    esp_err_t err = ledc_set_duty(LEDC_LOW_SPEED_MODE, ch->channel, duty);
    if (err != ESP_OK) return err;
    return ledc_update_duty(LEDC_LOW_SPEED_MODE, ch->channel);
}

esp_err_t pwm_ch_set_percent(pwm_ch_t *ch, float percent)
{
    if (!ch || !ch->inited) {
        return ESP_ERR_INVALID_STATE;
    }
    if (percent < 0.0f) percent = 0.0f;
    if (percent > 100.0f) percent = 100.0f;
    uint32_t duty = (uint32_t)(percent * (float)ch->max_duty / 100.0f + 0.5f);
    return pwm_ch_set_duty(ch, duty);
}

esp_err_t pwm_ch_set_pulse_us(pwm_ch_t *ch, uint32_t pulse_us)
{
    if (!ch || !ch->inited || ch->freq_hz == 0) {
        return ESP_ERR_INVALID_STATE;
    }
    uint32_t period_us = 1000000u / ch->freq_hz;
    if (pulse_us > period_us) {
        return ESP_ERR_INVALID_ARG;
    }
    uint32_t duty = (uint32_t)((uint64_t)pulse_us * ch->max_duty / period_us);
    return pwm_ch_set_duty(ch, duty);
}

esp_err_t pwm_ch_stop(pwm_ch_t *ch)
{
    if (!ch || !ch->inited) {
        return ESP_ERR_INVALID_STATE;
    }
    return pwm_ch_set_duty(ch, 0);
}

esp_err_t pwm_ch_deinit(pwm_ch_t *ch)
{
    if (!ch) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!ch->inited) {
        return ESP_OK;
    }
    ledc_stop(LEDC_LOW_SPEED_MODE, ch->channel, 0);
    gpio_reset_pin((gpio_num_t)ch->gpio);
    s_channel_used &= ~(1u << (unsigned)ch->channel);
    ch->inited = false;
    return ESP_OK;
}
