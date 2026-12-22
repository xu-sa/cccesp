#include "ssd1306.h"

#include <stddef.h>
#include <string.h>

#include "font6x12.h"

#define SSD1306_CMD_DISPLAY_OFF 0xAE
#define SSD1306_CMD_DISPLAY_ON  0xAF

static const uint8_t s_init_cmds[] = {
    SSD1306_CMD_DISPLAY_OFF,   /* display off */
    0xD5, 0x80,       /* clock divide ratio */
    0xA8, 0x3F,       /* multiplex ratio 64 */
    0xD3, 0x00,       /* display offset */
    0x40,             /* start line 0 */
    0x8D, 0x14,       /* charge pump enable */
    0x20, 0x02,       /* page addressing mode */
    0xA1,             /* segment remap */
    0xC8,             /* COM scan direction */
    0xDA, 0x12,       /* COM pins hardware config */
    0x81, 0xCF,       /* contrast */
    0xD9, 0xF1,       /* pre-charge period */
    0xDB, 0x40,       /* VCOMH deselect level */
    0xA4,             /* display resume */
    0xA6,             /* normal display */
    0x2E,             /* deactivate scroll */
    SSD1306_CMD_DISPLAY_ON,    /* display on */
};

static esp_err_t write_cmds(ssd1306_t *dev, const uint8_t *cmds, size_t len)
{
    uint8_t buf[32];
    if (len == 0 || len > sizeof(buf) - 1) {
        return ESP_ERR_INVALID_SIZE;
    }
    buf[0] = 0x00; /* Co=0, D/C=0 */
    memcpy(&buf[1], cmds, len);
    return i2c_dev_write(&dev->i2c, buf, len + 1);
}

esp_err_t ssd1306_init(ssd1306_t *dev, const ssd1306_cfg_t *cfg)
{
    if (!dev || !cfg || !cfg->bus) {
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t addr = cfg->addr ? cfg->addr : SSD1306_DEFAULT_ADDR;
    uint32_t freq = cfg->freq_hz ? cfg->freq_hz : 400000;

    esp_err_t err = i2c_bus_probe(cfg->bus, addr);
    if (err != ESP_OK) {
        return ESP_ERR_NOT_FOUND;
    }

    memset(dev, 0, sizeof(*dev));
    err = i2c_dev_init(&dev->i2c, cfg->bus, addr, freq);
    if (err != ESP_OK) {
        return err;
    }
    dev->width = SSD1306_WIDTH;
    dev->height = SSD1306_HEIGHT;

    err = write_cmds(dev, s_init_cmds, sizeof(s_init_cmds));
    if (err == ESP_OK) {
        dev->inited = true;
        err = ssd1306_flush(dev);
    }
    if (err != ESP_OK) {
        dev->inited = false;
        i2c_dev_del(&dev->i2c);
        return err;
    }
    return ESP_OK;
}

esp_err_t ssd1306_clear(ssd1306_t *dev)
{
    if (!dev || !dev->inited) {
        return ESP_ERR_INVALID_STATE;
    }
    memset(dev->framebuf, 0, sizeof(dev->framebuf));
    return ESP_OK;
}

esp_err_t ssd1306_text(ssd1306_t *dev, int col, int row, const char *ascii)
{
    if (!dev || !ascii || !dev->inited) {
        return ESP_ERR_INVALID_ARG;
    }
    if (col < 0 || row < 0) {
        return ESP_ERR_INVALID_ARG;
    }

    int x = col * FONT6X12_WIDTH;
    int y = row * FONT6X12_HEIGHT;
    if (x >= dev->width || y >= dev->height) {
        return ESP_OK;
    }

    for (const char *p = ascii; *p && x + FONT6X12_WIDTH <= dev->width; p++) {
        uint8_t c = (uint8_t)*p;
        if (c < FONT6X12_FIRST || c > FONT6X12_LAST) {
            c = '?';
        }
        const uint8_t *glyph = font6x12_data[c - FONT6X12_FIRST];
        for (int gy = 0; gy < FONT6X12_HEIGHT && y + gy < dev->height; gy++) {
            uint8_t bits = glyph[gy];
            int py = y + gy;
            for (int gx = 0; gx < FONT6X12_WIDTH; gx++) {
                if (bits & (1u << (5 - gx))) {
                    int px = x + gx;
                    if (px < dev->width) {
                        dev->framebuf[(py / 8) * dev->width + px] |=
                            (uint8_t)(1u << (py % 8));
                    }
                }
            }
        }
        x += FONT6X12_WIDTH;
    }
    return ESP_OK;
}

esp_err_t ssd1306_flush(ssd1306_t *dev)
{
    if (!dev || !dev->inited) {
        return ESP_ERR_INVALID_STATE;
    }

    int pages = dev->height / 8;
    for (int page = 0; page < pages; page++) {
        uint8_t cmd[4] = {
            0x00,                         /* command stream */
            (uint8_t)(0xB0 | page),       /* page start */
            0x00,                         /* column low nibble */
            0x10,                         /* column high nibble */
        };
        esp_err_t err = i2c_dev_write(&dev->i2c, cmd, sizeof(cmd));
        if (err != ESP_OK) {
            return err;
        }

        uint8_t data[1 + SSD1306_WIDTH];
        data[0] = 0x40; /* data stream */
        memcpy(&data[1], &dev->framebuf[page * dev->width], dev->width);
        err = i2c_dev_write(&dev->i2c, data, 1 + dev->width);
        if (err != ESP_OK) {
            return err;
        }
    }
    return ESP_OK;
}

esp_err_t ssd1306_deinit(ssd1306_t *dev)
{
    if (!dev) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!dev->inited) {
        return ESP_OK;
    }
    uint8_t off = SSD1306_CMD_DISPLAY_OFF;
    write_cmds(dev, &off, 1);
    esp_err_t err = i2c_dev_del(&dev->i2c);
    dev->inited = false;
    return err;
}
