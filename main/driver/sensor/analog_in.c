#include "analog_in.h"

#include <stddef.h>

#include "esp_adc/adc_cali_scheme.h"
#include "esp_log.h"
#include "periph_init.h"

static const char *TAG = "analog_in";

static esp_err_t cali_create(analog_in_t *dev, const analog_in_cfg_t *cfg)
{
#if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED
    adc_cali_curve_fitting_config_t cali_cfg = {
        .unit_id = periph_adc_unit_id(),
        .chan = cfg->channel,
        .atten = cfg->atten,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    return adc_cali_create_scheme_curve_fitting(&cali_cfg, &dev->cali);
#elif ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED
    adc_cali_line_fitting_config_t cali_cfg = {
        .unit_id = periph_adc_unit_id(),
        .atten = cfg->atten,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    return adc_cali_create_scheme_line_fitting(&cali_cfg, &dev->cali);
#else
    (void)dev;
    (void)cfg;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

static void cali_delete(adc_cali_handle_t handle)
{
    if (!handle) {
        return;
    }
#if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED
    adc_cali_delete_scheme_curve_fitting(handle);
#elif ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED
    adc_cali_delete_scheme_line_fitting(handle);
#else
    (void)handle;
#endif
}

esp_err_t analog_in_init(analog_in_t *dev, const analog_in_cfg_t *cfg)
{
    if (!dev || !cfg) {
        return ESP_ERR_INVALID_ARG;
    }
    adc_oneshot_unit_handle_t unit = periph_adc_unit();
    if (!unit) {
        return ESP_ERR_INVALID_STATE;
    }

    analog_in_t tmp = {0};
    tmp.unit = unit;
    tmp.channel = cfg->channel;
    tmp.atten = cfg->atten;

    adc_oneshot_chan_cfg_t chan_cfg = {
        .atten = cfg->atten,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    esp_err_t err = adc_oneshot_config_channel(unit, cfg->channel, &chan_cfg);
    if (err != ESP_OK) {
        return err;
    }

    if (cfg->use_calibration) {
        err = cali_create(&tmp, cfg);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "calibration unavailable (%s), using raw scaling",
                     esp_err_to_name(err));
            tmp.cali = NULL;
        }
    }

    tmp.inited = true;
    *dev = tmp;
    return ESP_OK;
}

esp_err_t analog_in_read_raw(analog_in_t *dev, int *raw)
{
    if (!dev || !raw) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!dev->inited) {
        return ESP_ERR_INVALID_STATE;
    }
    return adc_oneshot_read(dev->unit, dev->channel, raw);
}

esp_err_t analog_in_read_mv(analog_in_t *dev, int *millivolts)
{
    if (!dev || !millivolts) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!dev->inited) {
        return ESP_ERR_INVALID_STATE;
    }
    int raw = 0;
    esp_err_t err = adc_oneshot_read(dev->unit, dev->channel, &raw);
    if (err != ESP_OK) {
        return err;
    }
    if (dev->cali) {
        return adc_cali_raw_to_voltage(dev->cali, raw, millivolts);
    }
    /* 无校准时的粗略换算：默认 12-bit、3500mV 满量程附近 */
    *millivolts = (int)((int64_t)raw * 3300 / 4095);
    return ESP_OK;
}

esp_err_t analog_in_deinit(analog_in_t *dev)
{
    if (!dev) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!dev->inited) {
        return ESP_OK;
    }
    if (dev->cali) {
        cali_delete(dev->cali);
        dev->cali = NULL;
    }
    dev->inited = false;
    return ESP_OK;
}
