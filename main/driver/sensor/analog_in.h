#ifndef DRIVER_ANALOG_IN_H
#define DRIVER_ANALOG_IN_H

#include <stdbool.h>

#include "esp_err.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_oneshot.h"

typedef struct {
    adc_channel_t channel;
    adc_atten_t atten;
    bool use_calibration;
} analog_in_cfg_t;

typedef struct {
    adc_oneshot_unit_handle_t unit;
    adc_channel_t channel;
    adc_atten_t atten;
    adc_cali_handle_t cali;
    bool inited;
} analog_in_t;

esp_err_t analog_in_init(analog_in_t *dev, const analog_in_cfg_t *cfg);
esp_err_t analog_in_read_raw(analog_in_t *dev, int *raw);
esp_err_t analog_in_read_mv(analog_in_t *dev, int *millivolts);
esp_err_t analog_in_deinit(analog_in_t *dev);

#endif /* DRIVER_ANALOG_IN_H */
