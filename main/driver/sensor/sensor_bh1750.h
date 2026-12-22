#ifndef DRIVER_SENSOR_BH1750_H
#define DRIVER_SENSOR_BH1750_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "driver/i2c_master.h"
#include "bus_i2c.h"

#define BH1750_DEFAULT_ADDR 0x23

typedef struct {
    i2c_master_bus_handle_t bus;
    uint8_t addr;          /* 0 使用 BH1750_DEFAULT_ADDR；ADDR 高电平为 0x5C */
    uint32_t freq_hz;      /* 0 使用 400kHz */
} bh1750_cfg_t;

typedef struct {
    i2c_dev_t i2c;
    bool inited;
} bh1750_t;

esp_err_t bh1750_init(bh1750_t *dev, const bh1750_cfg_t *cfg);
esp_err_t bh1750_read(bh1750_t *dev, float *lux);
esp_err_t bh1750_deinit(bh1750_t *dev);

#endif /* DRIVER_SENSOR_BH1750_H */
