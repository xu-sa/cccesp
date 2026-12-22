#ifndef DRIVER_BUS_I2C_H
#define DRIVER_BUS_I2C_H

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "driver/i2c_master.h"

/* I2C 单次事务超时，避免异常从设备拖住调用者 */
#define I2C_DEV_XFER_TIMEOUT_MS 50

typedef struct {
    i2c_master_bus_handle_t bus;
    i2c_master_dev_handle_t dev;
    uint8_t addr;
} i2c_dev_t;

/* 在已初始化的 bus 上注册一个 7-bit 从设备 */
esp_err_t i2c_dev_init(i2c_dev_t *d, i2c_master_bus_handle_t bus,
                       uint8_t addr, uint32_t freq_hz);
esp_err_t i2c_dev_write(i2c_dev_t *d, const uint8_t *buf, size_t len);
esp_err_t i2c_dev_read(i2c_dev_t *d, uint8_t *buf, size_t len);
esp_err_t i2c_dev_write_read(i2c_dev_t *d,
                             const uint8_t *tx, size_t txlen,
                             uint8_t *rx, size_t rxlen);
esp_err_t i2c_dev_del(i2c_dev_t *d);

/* 探测地址是否有 ACK；返回 ESP_ERR_NOT_FOUND 表示无设备 */
esp_err_t i2c_bus_probe(i2c_master_bus_handle_t bus, uint8_t addr);

#endif /* DRIVER_BUS_I2C_H */
