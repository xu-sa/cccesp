#ifndef DRIVER_SENSOR_BME280_H
#define DRIVER_SENSOR_BME280_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "driver/i2c_master.h"
#include "bus_i2c.h"

#define BME280_DEFAULT_ADDR 0x76

typedef struct {
    i2c_master_bus_handle_t bus;
    uint8_t addr;          /* 0 使用 BME280_DEFAULT_ADDR (0x76/0x77) */
    uint32_t freq_hz;      /* 0 使用 400kHz */
} bme280_cfg_t;

typedef struct {
    float temperature_c;
    float humidity_rh;
    float pressure_hpa;
} bme280_sample_t;

typedef struct {
    i2c_dev_t i2c;

    uint16_t t1;
    int16_t t2;
    int16_t t3;
    uint16_t p1;
    int16_t p2, p3, p4, p5, p6, p7, p8, p9;
    uint8_t h1;
    int16_t h2;
    uint8_t h3;
    int16_t h4;
    int16_t h5;
    int8_t h6;

    int32_t t_fine;
    bool inited;
} bme280_t;

esp_err_t bme280_init(bme280_t *dev, const bme280_cfg_t *cfg);
esp_err_t bme280_read(bme280_t *dev, bme280_sample_t *out);
esp_err_t bme280_deinit(bme280_t *dev);

#endif /* DRIVER_SENSOR_BME280_H */
