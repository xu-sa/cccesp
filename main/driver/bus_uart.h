#ifndef DRIVER_BUS_UART_H
#define DRIVER_BUS_UART_H

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "driver/uart.h"

/* UART 端口由 periph_init() 安装并配置好，这里只是读写薄封装 */
esp_err_t uart_dev_write(uart_port_t port, const uint8_t *buf, size_t len);
int uart_dev_read(uart_port_t port, uint8_t *buf, size_t len, TickType_t timeout);
esp_err_t uart_dev_flush(uart_port_t port);

#endif /* DRIVER_BUS_UART_H */
