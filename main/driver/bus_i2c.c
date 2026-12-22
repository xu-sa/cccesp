#include "bus_i2c.h"

#include "esp_log.h"

static const char *TAG = "bus_i2c";

esp_err_t i2c_dev_init(i2c_dev_t *d, i2c_master_bus_handle_t bus,
                       uint8_t addr, uint32_t freq_hz)
{
    if (!d || !bus) {
        return ESP_ERR_INVALID_ARG;
    }
    d->bus = bus;
    d->dev = NULL;
    d->addr = addr;

    if (freq_hz == 0) {
        freq_hz = 400000;
    }

    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr,
        .scl_speed_hz = freq_hz,
    };
    esp_err_t err = i2c_master_bus_add_device(bus, &cfg, &d->dev);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "add device 0x%02x failed: %s", addr, esp_err_to_name(err));
        d->dev = NULL;
    }
    return err;
}

esp_err_t i2c_dev_write(i2c_dev_t *d, const uint8_t *buf, size_t len)
{
    if (!d || !d->dev || !buf || len == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    return i2c_master_transmit(d->dev, buf, len, I2C_DEV_XFER_TIMEOUT_MS);
}

esp_err_t i2c_dev_read(i2c_dev_t *d, uint8_t *buf, size_t len)
{
    if (!d || !d->dev || !buf || len == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    return i2c_master_receive(d->dev, buf, len, I2C_DEV_XFER_TIMEOUT_MS);
}

esp_err_t i2c_dev_write_read(i2c_dev_t *d,
                             const uint8_t *tx, size_t txlen,
                             uint8_t *rx, size_t rxlen)
{
    if (!d || !d->dev || !tx || txlen == 0 || !rx || rxlen == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    return i2c_master_transmit_receive(d->dev, tx, txlen, rx, rxlen,
                                       I2C_DEV_XFER_TIMEOUT_MS);
}

esp_err_t i2c_dev_del(i2c_dev_t *d)
{
    if (!d) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = ESP_OK;
    if (d->dev) {
        err = i2c_master_bus_rm_device(d->dev);
    }
    d->dev = NULL;
    d->bus = NULL;
    return err;
}

esp_err_t i2c_bus_probe(i2c_master_bus_handle_t bus, uint8_t addr)
{
    if (!bus) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = i2c_master_probe(bus, addr, I2C_DEV_XFER_TIMEOUT_MS);
    if (err != ESP_OK) {
        return ESP_ERR_NOT_FOUND;
    }
    return ESP_OK;
}
