#ifndef DRIVER_BUS_SPI_H
#define DRIVER_BUS_SPI_H

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "driver/spi_master.h"

typedef struct {
    spi_device_handle_t dev;
} spi_dev_t;

/* SPI bus 由 periph_init() 初始化，这里只添加/移除从设备 */
esp_err_t spi_dev_init(spi_dev_t *d, spi_host_device_t host,
                       const spi_device_interface_config_t *cfg);
esp_err_t spi_dev_transfer(spi_dev_t *d, const void *tx, void *rx, size_t len);
esp_err_t spi_dev_del(spi_dev_t *d);

#endif /* DRIVER_BUS_SPI_H */
