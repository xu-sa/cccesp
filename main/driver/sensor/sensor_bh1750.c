#include "sensor_bh1750.h"

#include <stddef.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define BH1750_CMD_POWER_ON      0x01
#define BH1750_CMD_CONT_H_RES    0x10
#define BH1750_CMD_RESET         0x07

static esp_err_t send_cmd(bh1750_t *dev, uint8_t cmd)
{
    return i2c_dev_write(&dev->i2c, &cmd, 1);
}

esp_err_t bh1750_init(bh1750_t *dev, const bh1750_cfg_t *cfg)
{
    if (!dev || !cfg || !cfg->bus) {
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t addr = cfg->addr ? cfg->addr : BH1750_DEFAULT_ADDR;
    uint32_t freq = cfg->freq_hz ? cfg->freq_hz : 400000;

    esp_err_t err = i2c_bus_probe(cfg->bus, addr);
    if (err != ESP_OK) {
        return ESP_ERR_NOT_FOUND;
    }

    bh1750_t tmp = {0};
    err = i2c_dev_init(&tmp.i2c, cfg->bus, addr, freq);
    if (err != ESP_OK) {
        return err;
    }

    err = send_cmd(&tmp, BH1750_CMD_POWER_ON);
    if (err == ESP_OK) {
        vTaskDelay(pdMS_TO_TICKS(10));
        err = send_cmd(&tmp, BH1750_CMD_RESET);
    }
    if (err == ESP_OK) {
        vTaskDelay(pdMS_TO_TICKS(10));
        err = send_cmd(&tmp, BH1750_CMD_CONT_H_RES);
    }
    if (err == ESP_OK) {
        /* 首次高分辨率测量约 120ms */
        vTaskDelay(pdMS_TO_TICKS(120));
    }
    if (err != ESP_OK) {
        i2c_dev_del(&tmp.i2c);
        return err;
    }

    tmp.inited = true;
    *dev = tmp;
    return ESP_OK;
}

esp_err_t bh1750_read(bh1750_t *dev, float *lux)
{
    if (!dev || !lux) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!dev->inited) {
        return ESP_ERR_INVALID_STATE;
    }

    uint8_t buf[2] = {0};
    esp_err_t err = i2c_dev_read(&dev->i2c, buf, sizeof(buf));
    if (err != ESP_OK) {
        return err;
    }
    uint16_t raw = ((uint16_t)buf[0] << 8) | buf[1];
    *lux = (float)raw / 1.2f;
    return ESP_OK;
}

esp_err_t bh1750_deinit(bh1750_t *dev)
{
    if (!dev) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!dev->inited) {
        return ESP_OK;
    }
    esp_err_t err = i2c_dev_del(&dev->i2c);
    dev->inited = false;
    return err;
}
