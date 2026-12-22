#ifndef DRIVER_BOARD_CONFIG_H
#define DRIVER_BOARD_CONFIG_H

/*
 * 板级硬件配置的唯一入口。
 *
 * 这里只定义 MCU 外设控制器的引脚/参数；具体设备实例（传感器地址、
 * 电机通道号等）由上层设备初始化代码引用这里的资源并传入驱动。
 * 换板子时只需要改这个文件。
 *
 * 注意：
 *  - UART0 已被 commandline.c 的终端占用，外设 UART 只能使用 UART_NUM_1/2。
 *  - ESP32-S3 上 GPIO26~37 通常接内部 Flash/PSRAM，GPIO19/20 为 USB，
 *    GPIO0/3/45/46 为 strapping，默认避开了这些引脚。
 */

#include "driver/i2c_master.h"
#include "driver/spi_master.h"
#include "driver/uart.h"
#include "esp_adc/adc_oneshot.h"

/* ---------------- I2C 控制器 ---------------- */
#define BOARD_I2C_ENABLE            1
#define BOARD_I2C_PORT              I2C_NUM_0
#define BOARD_I2C_SDA_GPIO          8
#define BOARD_I2C_SCL_GPIO          9
#define BOARD_I2C_FREQ_HZ           400000
#define BOARD_I2C_ENABLE_PULLUP     1

/* ---------------- SPI 控制器 ---------------- */
#define BOARD_SPI_ENABLE            1
#define BOARD_SPI_HOST              SPI2_HOST
#define BOARD_SPI_MOSI_GPIO         11
#define BOARD_SPI_MISO_GPIO         12
#define BOARD_SPI_SCLK_GPIO         13
#define BOARD_SPI_MAX_XFER          4096

/* ---------------- 外设 UART 控制器 ---------------- */
#define BOARD_UART_ENABLE           1
#define BOARD_UART_PORT             UART_NUM_1
#define BOARD_UART_TX_GPIO          17
#define BOARD_UART_RX_GPIO          18
#define BOARD_UART_BAUD             115200
#define BOARD_UART_BUF_SIZE         1024

/* ---------------- ADC 控制器 ---------------- */
#define BOARD_ADC_ENABLE            1
#define BOARD_ADC_UNIT              ADC_UNIT_1

/* ---------------- LEDC PWM timer 槽位 ---------------- */
/* 同一定时器上的通道共用频率/分辨率；不同频率的设备分配在不同槽位。 */
#define BOARD_PWM_SERVO_FREQ_HZ     50
#define BOARD_PWM_SERVO_RES_BITS    14
#define BOARD_PWM_MOTOR_FREQ_HZ     20000
#define BOARD_PWM_MOTOR_RES_BITS    10

#endif /* DRIVER_BOARD_CONFIG_H */
