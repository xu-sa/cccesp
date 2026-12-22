#ifndef DRIVER_SSD1306_H
#define DRIVER_SSD1306_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "driver/i2c_master.h"
#include "bus_i2c.h"

#define SSD1306_WIDTH      128
#define SSD1306_HEIGHT     64
#define SSD1306_BUF_SIZE   (SSD1306_WIDTH * SSD1306_HEIGHT / 8)
#define SSD1306_DEFAULT_ADDR 0x3C

/* 文本网格：6x12 字体，每行 21 字符，共 5 行（col 0..20, row 0..4） */

typedef struct {
    i2c_master_bus_handle_t bus;
    uint8_t addr;          /* 0 使用 SSD1306_DEFAULT_ADDR */
    uint32_t freq_hz;      /* 0 使用 400kHz */
} ssd1306_cfg_t;

typedef struct {
    i2c_dev_t i2c;
    uint8_t width;
    uint8_t height;
    uint8_t framebuf[SSD1306_BUF_SIZE];
    bool inited;
} ssd1306_t;

esp_err_t ssd1306_init(ssd1306_t *dev, const ssd1306_cfg_t *cfg);
esp_err_t ssd1306_clear(ssd1306_t *dev);

/* 在字符网格 (col,row) 写入 ASCII 文本到帧缓冲，超出部分截断 */
esp_err_t ssd1306_text(ssd1306_t *dev, int col, int row, const char *ascii);
esp_err_t ssd1306_flush(ssd1306_t *dev);
esp_err_t ssd1306_deinit(ssd1306_t *dev);

#endif /* DRIVER_SSD1306_H */
