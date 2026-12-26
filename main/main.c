
#include "sdkconfig.h"
#include "driver/uart.h"
#include "esp_event.h"
#include "nvs_flash.h"
#include "esp_littlefs.h"
#include "esp_netif_sntp.h"
#include "esp_log.h"
#include <sys/stat.h>
#include <time.h>

#include <sawifi.h>
#include "commandline.h"
#include "telegramBot.h"

#include "system.h"
#include "file.h"
#include "wifi.h"
#include "settings.h"
#include "scheduler.h"
#include "background.h"
#include "periph_init.h"


void app_main(void) {
    esp_log_level_set("esp-x509-crt-bundle", ESP_LOG_WARN);

    ESP_ERROR_CHECK(esp_event_loop_create_default());//default event loop: required by wifi/netif handlers    
    {//init filesystem
        esp_vfs_littlefs_conf_t conf = {
            .base_path = "/claw",
            .partition_label = "storage",
            .format_if_mount_failed = true,
            .dont_mount = false,
        };
        esp_err_t err = esp_vfs_littlefs_register(&conf);
        ESP_ERROR_CHECK(err);
    }
    {//init nvs storage
        esp_err_t ret = nvs_flash_init();
        if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
            ESP_ERROR_CHECK(nvs_flash_erase());
            ret = nvs_flash_init();
        }
        ESP_ERROR_CHECK(ret);
    }
    wifi_init_driver();
    
    {//init NTP
        setenv("TZ", CONFIG_CLAWBOT_TIMEZONE, 1);
        tzset();

        esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
        esp_err_t err = esp_netif_sntp_init(&config);
        if (err == ESP_OK) {
            ESP_LOGI("SNTP", "SNTP service started (pool.ntp.org)");
        } else {
            ESP_LOGW("SNTP", "SNTP init failed: %s", esp_err_to_name(err));
        }
    }

    {//init terminal UART
        uart_config_t cfg = {
            .baud_rate  = TERM_BAUDRATE,
            .data_bits  = UART_DATA_8_BITS,
            .parity     = UART_PARITY_DISABLE,
            .stop_bits  = UART_STOP_BITS_1,
            .flow_ctrl  = UART_HW_FLOWCTRL_DISABLE,
            .source_clk = UART_SCLK_DEFAULT,
        };
        ESP_ERROR_CHECK(uart_driver_install(TERM_UART, TERM_BUF_SIZE, TERM_BUF_SIZE, 0, NULL, 0));
        ESP_ERROR_CHECK(uart_param_config(TERM_UART, &cfg));
        ESP_ERROR_CHECK(uart_set_pin(TERM_UART, TERM_TX_PIN, TERM_RX_PIN,UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    }

    // ESP_ERROR_CHECK(periph_init());

    wifi_sta_auto();

    toolkit_system_register();
    toolkit_file_register();
    toolkit_wifi_register();
    toolkit_settings_register();
    toolkit_scheduler_register();
    scheduler_set_trigger(telegrambot_trigger);
    toolkit_background_register();
    background_set_trigger(telegrambot_trigger);

    telegrambot_start();
    terminal_loop();
}
