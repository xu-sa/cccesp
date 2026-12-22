#ifndef DRIVER_PERIPH_INIT_H
#define DRIVER_PERIPH_INIT_H

/*
 * MCU 外设控制器初始化：I2C / SPI / UART / ADC / LEDC timer。
 * 不初始化具体设备；设备驱动通过这里的 getter 获取共享控制器句柄。
 */

#include "esp_err.h"
#include "board_config.h"

/* 幂等初始化；app_main 中调用一次 */
esp_err_t periph_init(void);
bool periph_is_initialized(void);

/* 共享控制器句柄；对应控制器未启用时返回 NULL */
i2c_master_bus_handle_t periph_i2c_bus(void);
spi_host_device_t periph_spi_host(void);
uart_port_t periph_uart_port(void);
adc_oneshot_unit_handle_t periph_adc_unit(void);
adc_unit_t periph_adc_unit_id(void);

bool periph_spi_ready(void);
bool periph_uart_ready(void);

#endif /* DRIVER_PERIPH_INIT_H */
