#ifndef DRIVER_FONT6X12_H
#define DRIVER_FONT6X12_H

#include <stdint.h>

/*
 * 6x12 ASCII 点阵字体（可打印字符 0x20..0x7E）。
 * 每个字形 12 字节，每字节表示一行 6 个像素，bit5 为最左侧像素。
 * 字形数据派生自 Terminus Font（SIL Open Font License 1.1）。
 */

#define FONT6X12_FIRST   0x20
#define FONT6X12_LAST    0x7E
#define FONT6X12_COUNT   (FONT6X12_LAST - FONT6X12_FIRST + 1)
#define FONT6X12_WIDTH   6
#define FONT6X12_HEIGHT  12

extern const uint8_t font6x12_data[FONT6X12_COUNT][FONT6X12_HEIGHT];

#endif /* DRIVER_FONT6X12_H */
