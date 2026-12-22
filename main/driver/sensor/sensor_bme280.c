#include "sensor_bme280.h"

#include <stddef.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define BME280_REG_CALIB00   0x88
#define BME280_REG_CHIP_ID   0xD0
#define BME280_REG_CALIB26   0xE1
#define BME280_REG_CTRL_HUM  0xF2
#define BME280_REG_STATUS    0xF3
#define BME280_REG_CTRL_MEAS 0xF4
#define BME280_REG_CONFIG    0xF5
#define BME280_REG_PRESS_MSB 0xF7

#define BME280_CHIP_ID       0x60

static esp_err_t read_regs(bme280_t *dev, uint8_t reg, uint8_t *buf, size_t len)
{
    uint8_t tx = reg;
    return i2c_dev_write_read(&dev->i2c, &tx, 1, buf, len);
}

static esp_err_t write_reg(bme280_t *dev, uint8_t reg, uint8_t val)
{
    uint8_t tx[2] = { reg, val };
    return i2c_dev_write(&dev->i2c, tx, sizeof(tx));
}

static int32_t compensate_temperature(bme280_t *dev, uint32_t adc_t)
{
    int32_t var1 = ((((adc_t >> 3) - ((int32_t)dev->t1 << 1))) *
                    ((int32_t)dev->t2)) >> 11;
    int32_t var2 = (((((adc_t >> 4) - ((int32_t)dev->t1)) *
                       ((adc_t >> 4) - ((int32_t)dev->t1))) >> 12) *
                    ((int32_t)dev->t3)) >> 14;
    dev->t_fine = var1 + var2;
    return (dev->t_fine * 5 + 128) >> 8; /* 0.01 °C */
}

static uint32_t compensate_pressure(bme280_t *dev, uint32_t adc_p)
{
    int64_t var1 = ((int64_t)dev->t_fine) - 128000;
    int64_t var2 = var1 * var1 * (int64_t)dev->p6;
    var2 = var2 + ((var1 * (int64_t)dev->p5) << 17);
    var2 = var2 + (((int64_t)dev->p4) << 35);
    var1 = ((var1 * var1 * (int64_t)dev->p3) >> 8) +
           ((var1 * (int64_t)dev->p2) << 12);
    var1 = (((((int64_t)1) << 47) + var1)) * ((int64_t)dev->p1) >> 33;
    if (var1 == 0) {
        return 0;
    }
    int64_t p = 1048576 - adc_p;
    p = (((p << 31) - var2) * 3125) / var1;
    var1 = (((int64_t)dev->p9) * (p >> 13) * (p >> 13)) >> 25;
    var2 = (((int64_t)dev->p8) * p) >> 19;
    p = ((p + var1 + var2) >> 8) + (((int64_t)dev->p7) << 4);
    return (uint32_t)p; /* Q24.8 Pa */
}

static uint32_t compensate_humidity(bme280_t *dev, uint32_t adc_h)
{
    int32_t v = dev->t_fine - ((int32_t)76800);
    v = (((((adc_h << 14) - (((int32_t)dev->h4) << 20) -
            (((int32_t)dev->h5) * v)) + ((int32_t)16384)) >> 15) *
         (((((((v * ((int32_t)dev->h6)) >> 10) *
              (((v * ((int32_t)dev->h3)) >> 11) + ((int32_t)32768))) >> 10) +
             ((int32_t)2097152)) * ((int32_t)dev->h2) + 8192) >> 14));
    v = v - (((((v >> 15) * (v >> 15)) >> 7) * ((int32_t)dev->h1)) >> 4);
    v = v < 0 ? 0 : v;
    v = v > 419430400 ? 419430400 : v;
    return (uint32_t)(v >> 12); /* Q22.10 %RH */
}

esp_err_t bme280_init(bme280_t *dev, const bme280_cfg_t *cfg)
{
    if (!dev || !cfg || !cfg->bus) {
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t addr = cfg->addr ? cfg->addr : BME280_DEFAULT_ADDR;
    uint32_t freq = cfg->freq_hz ? cfg->freq_hz : 400000;

    esp_err_t err = i2c_bus_probe(cfg->bus, addr);
    if (err != ESP_OK) {
        return ESP_ERR_NOT_FOUND;
    }

    bme280_t tmp;
    memset(&tmp, 0, sizeof(tmp));
    err = i2c_dev_init(&tmp.i2c, cfg->bus, addr, freq);
    if (err != ESP_OK) {
        return err;
    }

    uint8_t chip = 0;
    err = read_regs(&tmp, BME280_REG_CHIP_ID, &chip, 1);
    if (err != ESP_OK || chip != BME280_CHIP_ID) {
        i2c_dev_del(&tmp.i2c);
        return ESP_ERR_NOT_FOUND;
    }

    /* 温度/气压校准系数：0x88..0xA1 共 26 字节，其中 0xA0 保留、0xA1 为 H1 */
    uint8_t cal[26] = {0};
    err = read_regs(&tmp, BME280_REG_CALIB00, cal, sizeof(cal));
    if (err != ESP_OK) {
        i2c_dev_del(&tmp.i2c);
        return err;
    }
    tmp.t1 = (uint16_t)(cal[0] | (cal[1] << 8));
    tmp.t2 = (int16_t)(cal[2] | (cal[3] << 8));
    tmp.t3 = (int16_t)(cal[4] | (cal[5] << 8));
    tmp.p1 = (uint16_t)(cal[6] | (cal[7] << 8));
    tmp.p2 = (int16_t)(cal[8] | (cal[9] << 8));
    tmp.p3 = (int16_t)(cal[10] | (cal[11] << 8));
    tmp.p4 = (int16_t)(cal[12] | (cal[13] << 8));
    tmp.p5 = (int16_t)(cal[14] | (cal[15] << 8));
    tmp.p6 = (int16_t)(cal[16] | (cal[17] << 8));
    tmp.p7 = (int16_t)(cal[18] | (cal[19] << 8));
    tmp.p8 = (int16_t)(cal[20] | (cal[21] << 8));
    tmp.p9 = (int16_t)(cal[22] | (cal[23] << 8));
    tmp.h1 = cal[25];

    /* 湿度校准系数：0xE1..0xE7 */
    uint8_t hcal[7] = {0};
    err = read_regs(&tmp, BME280_REG_CALIB26, hcal, sizeof(hcal));
    if (err != ESP_OK) {
        i2c_dev_del(&tmp.i2c);
        return err;
    }
    tmp.h2 = (int16_t)(hcal[0] | (hcal[1] << 8));
    tmp.h3 = hcal[2];
    tmp.h4 = (int16_t)((hcal[3] << 4) | (hcal[4] & 0x0F));
    tmp.h5 = (int16_t)((hcal[5] << 4) | (hcal[4] >> 4));
    tmp.h6 = (int8_t)hcal[6];

    /* config: standby 1000ms, filter off; ctrl_hum: x1; ctrl_meas: T/P x1 normal */
    err = write_reg(&tmp, BME280_REG_CONFIG, 0xA0);
    if (err == ESP_OK) err = write_reg(&tmp, BME280_REG_CTRL_HUM, 0x01);
    if (err == ESP_OK) err = write_reg(&tmp, BME280_REG_CTRL_MEAS, 0x27);
    if (err != ESP_OK) {
        i2c_dev_del(&tmp.i2c);
        return err;
    }

    vTaskDelay(pdMS_TO_TICKS(20));

    tmp.inited = true;
    *dev = tmp;
    return ESP_OK;
}

esp_err_t bme280_read(bme280_t *dev, bme280_sample_t *out)
{
    if (!dev || !out) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!dev->inited) {
        return ESP_ERR_INVALID_STATE;
    }

    uint8_t b[8] = {0};
    esp_err_t err = read_regs(dev, BME280_REG_PRESS_MSB, b, sizeof(b));
    if (err != ESP_OK) {
        return err;
    }

    uint32_t adc_p = ((uint32_t)b[0] << 12) | ((uint32_t)b[1] << 4) | (b[2] >> 4);
    uint32_t adc_t = ((uint32_t)b[3] << 12) | ((uint32_t)b[4] << 4) | (b[5] >> 4);
    uint32_t adc_h = ((uint32_t)b[6] << 8) | b[7];

    int32_t t = compensate_temperature(dev, adc_t);
    uint32_t p = compensate_pressure(dev, adc_p);
    uint32_t h = compensate_humidity(dev, adc_h);

    out->temperature_c = (float)t / 100.0f;
    out->pressure_hpa = (float)p / 25600.0f;
    out->humidity_rh = (float)h / 1024.0f;
    if (out->humidity_rh < 0.0f) out->humidity_rh = 0.0f;
    if (out->humidity_rh > 100.0f) out->humidity_rh = 100.0f;
    return ESP_OK;
}

esp_err_t bme280_deinit(bme280_t *dev)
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
