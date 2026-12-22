#include "bus_uart.h"

esp_err_t uart_dev_write(uart_port_t port, const uint8_t *buf, size_t len)
{
    if (!buf || len == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    int written = uart_write_bytes(port, buf, len);
    return (written == (int)len) ? ESP_OK : ESP_ERR_TIMEOUT;
}

int uart_dev_read(uart_port_t port, uint8_t *buf, size_t len, TickType_t timeout)
{
    if (!buf || len == 0) {
        return -1;
    }
    return uart_read_bytes(port, buf, (uint32_t)len, timeout);
}

esp_err_t uart_dev_flush(uart_port_t port)
{
    return uart_flush_input(port);
}
