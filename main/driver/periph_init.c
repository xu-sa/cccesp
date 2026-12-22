#include "periph_init.h"

#include <stdbool.h>
#include <stdint.h>

#include "esp_log.h"
#include "driver/gpio.h"

#include "pwm.h"

static const char *TAG = "periph_init";

static bool s_inited;
static i2c_master_bus_handle_t s_i2c_bus;
static adc_oneshot_unit_handle_t s_adc_unit;
static bool s_spi_ready;
static bool s_uart_ready;

/* 仅用于检查控制器引脚之间是否重复；设备引脚由设备配置自行负责。 */
static uint64_t s_claimed_pins;

static esp_err_t claim_pin(int gpio, const char *owner)
{
    if (gpio < 0) {
        return ESP_OK;
    }
    if (!GPIO_IS_VALID_GPIO(gpio)) {
        ESP_LOGE(TAG, "invalid GPIO %d for %s", gpio, owner);
        return ESP_ERR_INVALID_ARG;
    }
    if (s_claimed_pins & (1ULL << gpio)) {
        ESP_LOGE(TAG, "GPIO %d already claimed (conflict on %s)", gpio, owner);
        return ESP_ERR_INVALID_ARG;
    }
    s_claimed_pins |= (1ULL << gpio);
    return ESP_OK;
}

static esp_err_t init_i2c(void)
{
#if BOARD_I2C_ENABLE
    esp_err_t err = claim_pin(BOARD_I2C_SDA_GPIO, "i2c sda");
    if (err != ESP_OK) return err;
    err = claim_pin(BOARD_I2C_SCL_GPIO, "i2c scl");
    if (err != ESP_OK) return err;

    i2c_master_bus_config_t cfg = {
        .i2c_port = BOARD_I2C_PORT,
        .sda_io_num = BOARD_I2C_SDA_GPIO,
        .scl_io_num = BOARD_I2C_SCL_GPIO,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = BOARD_I2C_ENABLE_PULLUP,
    };
    err = i2c_new_master_bus(&cfg, &s_i2c_bus);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2c bus init failed: %s", esp_err_to_name(err));
        s_i2c_bus = NULL;
    }
    return err;
#else
    return ESP_OK;
#endif
}

static esp_err_t init_spi(void)
{
#if BOARD_SPI_ENABLE
    esp_err_t err = claim_pin(BOARD_SPI_MOSI_GPIO, "spi mosi");
    if (err != ESP_OK) return err;
    err = claim_pin(BOARD_SPI_MISO_GPIO, "spi miso");
    if (err != ESP_OK) return err;
    err = claim_pin(BOARD_SPI_SCLK_GPIO, "spi sclk");
    if (err != ESP_OK) return err;

    spi_bus_config_t cfg = {
        .mosi_io_num = BOARD_SPI_MOSI_GPIO,
        .miso_io_num = BOARD_SPI_MISO_GPIO,
        .sclk_io_num = BOARD_SPI_SCLK_GPIO,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .data4_io_num = -1,
        .data5_io_num = -1,
        .data6_io_num = -1,
        .data7_io_num = -1,
        .max_transfer_sz = BOARD_SPI_MAX_XFER,
    };
    err = spi_bus_initialize(BOARD_SPI_HOST, &cfg, SPI_DMA_CH_AUTO);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "spi bus init failed: %s", esp_err_to_name(err));
        return err;
    }
    s_spi_ready = true;
    return ESP_OK;
#else
    return ESP_OK;
#endif
}

static esp_err_t init_uart(void)
{
#if BOARD_UART_ENABLE
    esp_err_t err = claim_pin(BOARD_UART_TX_GPIO, "uart tx");
    if (err != ESP_OK) return err;
    err = claim_pin(BOARD_UART_RX_GPIO, "uart rx");
    if (err != ESP_OK) return err;

    uart_config_t cfg = {
        .baud_rate = BOARD_UART_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    err = uart_driver_install(BOARD_UART_PORT, BOARD_UART_BUF_SIZE,
                              BOARD_UART_BUF_SIZE, 0, NULL, 0);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "uart driver install failed: %s", esp_err_to_name(err));
        return err;
    }
    err = uart_param_config(BOARD_UART_PORT, &cfg);
    if (err == ESP_OK) {
        err = uart_set_pin(BOARD_UART_PORT, BOARD_UART_TX_GPIO,
                           BOARD_UART_RX_GPIO, UART_PIN_NO_CHANGE,
                           UART_PIN_NO_CHANGE);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "uart config failed: %s", esp_err_to_name(err));
        uart_driver_delete(BOARD_UART_PORT);
        return err;
    }
    s_uart_ready = true;
    return ESP_OK;
#else
    return ESP_OK;
#endif
}

static esp_err_t init_adc(void)
{
#if BOARD_ADC_ENABLE
    adc_oneshot_unit_init_cfg_t cfg = {
        .unit_id = BOARD_ADC_UNIT,
        .clk_src = ADC_RTC_CLK_SRC_DEFAULT,
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };
    esp_err_t err = adc_oneshot_new_unit(&cfg, &s_adc_unit);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "adc unit init failed: %s", esp_err_to_name(err));
        s_adc_unit = NULL;
    }
    return err;
#else
    return ESP_OK;
#endif
}

esp_err_t periph_init(void)
{
    if (s_inited) {
        return ESP_OK;
    }

    s_claimed_pins = 0;

    esp_err_t err = init_i2c();
    if (err != ESP_OK) return err;

    err = init_spi();
    if (err != ESP_OK) return err;

    err = init_uart();
    if (err != ESP_OK) return err;

    err = init_adc();
    if (err != ESP_OK) return err;

    err = pwm_timers_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "pwm timer init failed: %s", esp_err_to_name(err));
        return err;
    }

    s_inited = true;
    ESP_LOGI(TAG, "peripheral controllers initialized");
    return ESP_OK;
}

bool periph_is_initialized(void)
{
    return s_inited;
}

i2c_master_bus_handle_t periph_i2c_bus(void)
{
    return s_i2c_bus;
}

spi_host_device_t periph_spi_host(void)
{
    return BOARD_SPI_HOST;
}

uart_port_t periph_uart_port(void)
{
    return BOARD_UART_PORT;
}

adc_oneshot_unit_handle_t periph_adc_unit(void)
{
    return s_adc_unit;
}

adc_unit_t periph_adc_unit_id(void)
{
    return BOARD_ADC_UNIT;
}

bool periph_spi_ready(void)
{
    return s_spi_ready;
}

bool periph_uart_ready(void)
{
    return s_uart_ready;
}
