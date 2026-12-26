#ifndef DRIVER_BOARD_CONFIG_H
#define DRIVER_BOARD_CONFIG_H

/*
 * 板级硬件配置入口，具体选项由 Kconfig 的
 * "Toolkit -> Board Configuration" 菜单管理：
 *   - Default mode: 使用内置默认引脚（无需生成自定义配置项）
 *   - Custom BUS pins: 可单独开关 I2C/SPI/UART 并修改端口、引脚与参数
 *
 * 本文件只负责把 Kconfig 的 CONFIG_* 映射为驱动层使用的 BOARD_* 宏；
 * 具体设备实例（传感器地址、电机通道号等）仍由上层初始化代码引用。
 *
 * 注意：
 *  - 终端 UART 端口由 ClawBot Configuration -> Terminal UART 选择（默认 UART0）；
 *    外设 UART 需避开终端所选端口，Kconfig 会隐藏冲突选项。
 *  - ESP32-S3 上 GPIO26~37 通常接内部 Flash/PSRAM，GPIO19/20 为 USB，
 *    GPIO0/3/45/46 为 strapping，默认避开了这些引脚。
 */

#include "sdkconfig.h"

#include "driver/i2c_master.h"
#include "driver/spi_master.h"
#include "driver/uart.h"
#include "esp_adc/adc_oneshot.h"

/* ---------------- I2C 控制器 ---------------- */
#ifdef CONFIG_CLAWBOT_BOARD_BUS_CUSTOM
  #ifdef CONFIG_CLAWBOT_BOARD_I2C_ENABLE
    #define BOARD_I2C_ENABLE        1
  #else
    #define BOARD_I2C_ENABLE        0
  #endif
  #if CONFIG_CLAWBOT_BOARD_I2C_PORT_1
    #define BOARD_I2C_PORT          I2C_NUM_1
  #else
    #define BOARD_I2C_PORT          I2C_NUM_0
  #endif
  #define BOARD_I2C_SDA_GPIO        CONFIG_CLAWBOT_BOARD_I2C_SDA_GPIO
  #define BOARD_I2C_SCL_GPIO        CONFIG_CLAWBOT_BOARD_I2C_SCL_GPIO
  #define BOARD_I2C_FREQ_HZ         CONFIG_CLAWBOT_BOARD_I2C_FREQ_HZ
  #ifdef CONFIG_CLAWBOT_BOARD_I2C_ENABLE_PULLUP
    #define BOARD_I2C_ENABLE_PULLUP  1
  #else
    #define BOARD_I2C_ENABLE_PULLUP  0
  #endif
#else
  #define BOARD_I2C_ENABLE          1
  #define BOARD_I2C_PORT            I2C_NUM_0
  #define BOARD_I2C_SDA_GPIO        8
  #define BOARD_I2C_SCL_GPIO        9
  #define BOARD_I2C_FREQ_HZ         400000
  #define BOARD_I2C_ENABLE_PULLUP   1
#endif

/* ---------------- SPI 控制器 ---------------- */
#ifdef CONFIG_CLAWBOT_BOARD_BUS_CUSTOM
  #ifdef CONFIG_CLAWBOT_BOARD_SPI_ENABLE
    #define BOARD_SPI_ENABLE        1
  #else
    #define BOARD_SPI_ENABLE        0
  #endif
  #if CONFIG_CLAWBOT_BOARD_SPI_HOST_3
    #define BOARD_SPI_HOST          SPI3_HOST
  #else
    #define BOARD_SPI_HOST          SPI2_HOST
  #endif
  #define BOARD_SPI_MOSI_GPIO       CONFIG_CLAWBOT_BOARD_SPI_MOSI_GPIO
  #define BOARD_SPI_MISO_GPIO       CONFIG_CLAWBOT_BOARD_SPI_MISO_GPIO
  #define BOARD_SPI_SCLK_GPIO       CONFIG_CLAWBOT_BOARD_SPI_SCLK_GPIO
  #define BOARD_SPI_MAX_XFER        CONFIG_CLAWBOT_BOARD_SPI_MAX_XFER
#else
  #define BOARD_SPI_ENABLE          1
  #define BOARD_SPI_HOST            SPI2_HOST
  #define BOARD_SPI_MOSI_GPIO       11
  #define BOARD_SPI_MISO_GPIO       12
  #define BOARD_SPI_SCLK_GPIO       13
  #define BOARD_SPI_MAX_XFER        4096
#endif

/* ---------------- 外设 UART 控制器 ---------------- */
#ifdef CONFIG_CLAWBOT_BOARD_BUS_CUSTOM
  #ifdef CONFIG_CLAWBOT_BOARD_UART_ENABLE
    #define BOARD_UART_ENABLE       1
  #else
    #define BOARD_UART_ENABLE       0
  #endif
  #if CONFIG_CLAWBOT_BOARD_UART_PORT_2
    #define BOARD_UART_PORT         UART_NUM_2
  #else
    #define BOARD_UART_PORT         UART_NUM_1
  #endif
  #define BOARD_UART_TX_GPIO        CONFIG_CLAWBOT_BOARD_UART_TX_GPIO
  #define BOARD_UART_RX_GPIO        CONFIG_CLAWBOT_BOARD_UART_RX_GPIO
  #define BOARD_UART_BAUD           CONFIG_CLAWBOT_BOARD_UART_BAUD
  #define BOARD_UART_BUF_SIZE       CONFIG_CLAWBOT_BOARD_UART_BUF_SIZE
#else
  #define BOARD_UART_TX_GPIO        17
  #define BOARD_UART_RX_GPIO        18
  #define BOARD_UART_BAUD           115200
  #define BOARD_UART_BUF_SIZE       1024
  #if CONFIG_SOC_UART_NUM > 1
    #ifdef CONFIG_CLAWBOT_TERM_UART_1
      #if CONFIG_SOC_UART_NUM > 2
        #define BOARD_UART_ENABLE       1
        #define BOARD_UART_PORT         UART_NUM_2
      #else
        #define BOARD_UART_ENABLE       0
        #define BOARD_UART_PORT         UART_NUM_1
      #endif
    #else
      #define BOARD_UART_ENABLE         1
      #define BOARD_UART_PORT           UART_NUM_1
    #endif
  #else
    #define BOARD_UART_ENABLE           0
    #define BOARD_UART_PORT             UART_NUM_0
  #endif
#endif

/* ---------------- ADC 控制器 ---------------- */
#ifdef CONFIG_CLAWBOT_BOARD_ADC_ENABLE
  #define BOARD_ADC_ENABLE          1
#else
  #define BOARD_ADC_ENABLE          0
#endif
#if CONFIG_CLAWBOT_BOARD_ADC_UNIT_2
  #define BOARD_ADC_UNIT            ADC_UNIT_2
#else
  #define BOARD_ADC_UNIT            ADC_UNIT_1
#endif

/* ---------------- LEDC PWM timer 槽位 ---------------- */
/* 同一定时器上的通道共用频率/分辨率；不同频率的设备分配在不同槽位。 */
#define BOARD_PWM_SERVO_FREQ_HZ     CONFIG_CLAWBOT_BOARD_PWM_SERVO_FREQ_HZ
#define BOARD_PWM_SERVO_RES_BITS    CONFIG_CLAWBOT_BOARD_PWM_SERVO_RES_BITS
#define BOARD_PWM_MOTOR_FREQ_HZ     CONFIG_CLAWBOT_BOARD_PWM_MOTOR_FREQ_HZ
#define BOARD_PWM_MOTOR_RES_BITS    CONFIG_CLAWBOT_BOARD_PWM_MOTOR_RES_BITS

/* ---------------- 编译期能力/冲突兜底检查 ---------------- */
#ifdef CONFIG_CLAWBOT_BOARD_BUS_CUSTOM
  #if defined(CONFIG_CLAWBOT_BOARD_I2C_PORT_1) && (CONFIG_SOC_I2C_NUM < 2)
    #error "I2C_NUM_1 is not supported by this SoC"
  #endif
  #if defined(CONFIG_CLAWBOT_BOARD_SPI_HOST_3) && (CONFIG_SOC_SPI_PERIPH_NUM < 3)
    #error "SPI3_HOST is not supported by this SoC"
  #endif
  #if defined(CONFIG_CLAWBOT_BOARD_UART_PORT_2) && (CONFIG_SOC_UART_NUM < 3)
    #error "UART_NUM_2 is not supported by this SoC"
  #endif
  #if defined(CONFIG_CLAWBOT_BOARD_UART_PORT_1) && defined(CONFIG_CLAWBOT_TERM_UART_1)
    #error "Auxiliary UART and terminal cannot both use UART_NUM_1"
  #endif
  #if defined(CONFIG_CLAWBOT_BOARD_UART_PORT_2) && defined(CONFIG_CLAWBOT_TERM_UART_2)
    #error "Auxiliary UART and terminal cannot both use UART_NUM_2"
  #endif
#endif

#endif /* DRIVER_BOARD_CONFIG_H */
