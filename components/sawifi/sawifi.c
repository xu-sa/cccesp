#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_log.h"
#include "esp_event.h"
#include "esp_event_base.h"
#include <string.h>
#include "sawifi.h"

const char* TAG="Wifi manager";
esp_event_handler_instance_t ip_event_handle;
esp_event_handler_instance_t wifi_event_handle;

void handle_wifi_ip_event(void* arg, esp_event_base_t event_base, int32_t event_id, void* event_data) {
    if (event_base == WIFI_EVENT) {
        switch (event_id) {
            //STA
            case WIFI_EVENT_STA_START:
                esp_wifi_connect();
                ESP_LOGI(TAG," Starting Connecting to network\n");
                break;
            case WIFI_EVENT_STA_CONNECTED:
                wifi_event_sta_connected_t* event_std_connect = (wifi_event_sta_connected_t*) event_data;
                ESP_LOGI(TAG," Succeed Connecting to network AP: %s , Allocating IP....\n",event_std_connect->ssid);
                break;
            case WIFI_EVENT_STA_DISCONNECTED:
                ESP_LOGI(TAG, "WiFi disconnected, attempting to reconnect...");
                esp_wifi_connect();
                break;
            case WIFI_EVENT_STA_STOP:
                ESP_LOGI(TAG, "WiFi Turned off...");
                break;
            //AP
            case WIFI_EVENT_AP_START:
                ESP_LOGI(TAG, "AP mode started");
                break;
            case WIFI_EVENT_AP_STACONNECTED:
                wifi_event_ap_staconnected_t* event_ap_connect = (wifi_event_ap_staconnected_t*) event_data;
                ESP_LOGI(TAG, "Station joined, AID=%d", event_ap_connect->aid);
                break;
            case WIFI_EVENT_AP_STADISCONNECTED:
                wifi_event_ap_stadisconnected_t* event_ap_disconnect = (wifi_event_ap_stadisconnected_t*) event_data;
                ESP_LOGI(TAG, "Station  left, AID=%d",event_ap_disconnect->aid);
                break;
            case WIFI_EVENT_AP_STOP:
                ESP_LOGI(TAG, "AP mode stopped");
                break;
            case WIFI_EVENT_AP_WRONG_PASSWORD:
                ESP_LOGI(TAG,"a station tried to connect with wrong password ");
                break;
            default:
            // ESP_LOGI(TAG,"one WiFi event was Submitted.");
            break;
        }
    } else if (event_base == IP_EVENT) {
        switch (event_id){
            case IP_EVENT_STA_GOT_IP:
            ip_event_got_ip_t* event = (ip_event_got_ip_t*) event_data;
            ESP_LOGI(TAG, "station got IP from connected AP : "IPSTR, IP2STR(&event->ip_info.ip));
            break;
            case IP_EVENT_STA_LOST_IP:
            ESP_LOGI(TAG, "station lost IP and the IP is reset to 0");
            break;
            case IP_EVENT_ETH_GOT_IP:
            ESP_LOGI(TAG, "ethernet got IP from connected AP");
            break;
            case IP_EVENT_ETH_LOST_IP:
            ESP_LOGI(TAG, "ethernet lost IP and the IP is reset to 0");
            break;
            case IP_EVENT_TX_RX:
            ESP_LOGI(TAG, "transmitting/receiving data packet");
            break;
            default:
            ESP_LOGI(TAG,"one IP event was Submitted.");
            break;
        } 
    }
}

void wifi_ap_mode(){
    {
        wifi_mode_t current_mode;
        esp_err_t err = esp_wifi_get_mode(&current_mode);
        if (err == ESP_OK) {
            if (current_mode == WIFI_MODE_STA) {
                ESP_LOGI(TAG,"station mode is On which is conflicted with AP mode ! Turn it off first.");
                return;
            }
            else if(current_mode==WIFI_MODE_AP){
                ESP_LOGI(TAG,"AP mode is already on");
                return;
            }else ESP_LOGI(TAG,"activating AP mode");
        }else{
            ESP_LOGI(TAG,"Cant get current wifi mode");
            return;
        }
    }
    //esp_netif_create_default_wifi_ap();//create API for AP mode
    wifi_config_t ap_config = {
    .ap = {
        .ssid_len = 32,
        .channel = 6,
        .authmode = WIFI_AUTH_WPA2_PSK,
        .max_connection = 2,
        .beacon_interval = 100
    }
    };
    {
        memset(ap_config.ap.ssid, 0, 32);
        memset(ap_config.ap.password, 0, 64);
        memcpy(ap_config.ap.ssid, AP_SSID, 32);
        memcpy(ap_config.ap.password, AP_PASSWORD, 64);
    }
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP,&ap_config));
    ESP_ERROR_CHECK(esp_wifi_start());
}

void wifi_sta_mode(const char* ssid, const char* pass) {
    {
        wifi_mode_t current_mode;
        esp_err_t err = esp_wifi_get_mode(&current_mode);
        if (err == ESP_OK) {
            if (current_mode == WIFI_MODE_STA) {
                ESP_LOGI(TAG,"station mode is already on");
                return;
            }
            else if(current_mode==WIFI_MODE_AP){
                ESP_LOGI(TAG,"AP mode is On which is conflicted with station mode ! Turn it off first.");
                return;
            }else ESP_LOGI(TAG,"activating station mode");
        }else{
            ESP_LOGI(TAG,"Cant get current wifi mode");
            return;
        }
    }
    //esp_netif_create_default_wifi_sta();//create station mode API 
    wifi_config_t wifi_config = {
        .sta = {
            .threshold.rssi = -127,
            .scan_method = WIFI_ALL_CHANNEL_SCAN,
            .bssid_set=0,
        }
    };
    if (ssid && pass) {
        strlcpy((char*)wifi_config.sta.ssid, ssid, sizeof(wifi_config.sta.ssid));
        strlcpy((char*)wifi_config.sta.password, pass, sizeof(wifi_config.sta.password));
    } else {
        /* 无参数：使用 NVS 中已保存的 STA 配置（需 WIFI_STORAGE_FLASH） */
        wifi_config_t saved;
        if (esp_wifi_get_config(WIFI_IF_STA, &saved) != ESP_OK || saved.sta.ssid[0] == '\0') {
            ESP_LOGW(TAG, "No saved STA config in NVS, connect once with ssid/password first");
            return;
        }
        wifi_config = saved;
        ESP_LOGI(TAG, "Using saved STA config, SSID: %.32s", saved.sta.ssid);
    }
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));//set wifi mode as station mode
    /* set_config 在 WIFI_STORAGE_FLASH 下由 IDF 自动写入 NVS（esp_wifi.h attention 4），无需手动 nvs_set/commit */
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));//apply and persist config
    ESP_ERROR_CHECK(esp_wifi_start());//try to connect
}
void wifi_sta_auto(void) {
    wifi_sta_mode(NULL, NULL);
}

void wifi_shut_down() {
    esp_wifi_disconnect();
    esp_err_t err = esp_wifi_stop();
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "WiFi module deactivated");
    }
    esp_wifi_set_mode(WIFI_MODE_NULL);
}

void wifi_init_driver(){
    ESP_ERROR_CHECK(esp_netif_init());
    esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_FLASH));   /* 配置写入 NVS，重启后可用 wifi sta 无参重连 */
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, ESP_EVENT_ANY_ID,&handle_wifi_ip_event,NULL,&ip_event_handle));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT,ESP_EVENT_ANY_ID,&handle_wifi_ip_event,NULL,&wifi_event_handle));
    esp_wifi_set_mode(WIFI_MODE_NULL);
    ESP_LOGI(TAG, "WiFi driver Initiated...");
}
