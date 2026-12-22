#include "bus_spi.h"

#include <string.h>

esp_err_t spi_dev_init(spi_dev_t *d, spi_host_device_t host,
                       const spi_device_interface_config_t *cfg)
{
    if (!d || !cfg) {
        return ESP_ERR_INVALID_ARG;
    }
    d->dev = NULL;
    esp_err_t err = spi_bus_add_device(host, cfg, &d->dev);
    if (err != ESP_OK) {
        d->dev = NULL;
    }
    return err;
}

esp_err_t spi_dev_transfer(spi_dev_t *d, const void *tx, void *rx, size_t len)
{
    if (!d || !d->dev || len == 0 || (!tx && !rx)) {
        return ESP_ERR_INVALID_ARG;
    }

    spi_transaction_t t = {0};
    t.length = len * 8;
    t.tx_buffer = tx;
    t.rx_buffer = rx;
    t.rxlength = rx ? len * 8 : 0;
    return spi_device_transmit(d->dev, &t);
}

esp_err_t spi_dev_del(spi_dev_t *d)
{
    if (!d) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = ESP_OK;
    if (d->dev) {
        err = spi_bus_remove_device(d->dev);
    }
    d->dev = NULL;
    return err;
}
