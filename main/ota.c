#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "esp_err.h"
#include "esp_system.h"
#include "esp_app_desc.h"
#include "esp_https_ota.h"
#include "esp_ota_ops.h"
#include "esp_crt_bundle.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ota.h"
#define OTA_TASK_STACK 8192
#define OTA_TASK_PRIO  5

static const char *TAG = "OTA";
static volatile bool s_ota_busy = false;

static bool ota_url_allowed(const char *url)
{
    if (strncmp(url, "https://", 8) == 0)
        return true;
#if CONFIG_CLAWBOT_OTA_ALLOW_HTTP
    if (strncmp(url, "http://", 7) == 0)
        return true;
#endif
    return false;
}

 static void ota_task(void *arg)
{
    char *url = (char *)arg;
    bool use_tls = (strncmp(url, "https://", 8) == 0);

    /* 1) 确认 STA 已拿到 IP */
    esp_netif_t *sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t ip;
    if (!sta || esp_netif_get_ip_info(sta, &ip) != ESP_OK || ip.ip.addr == 0) {
        ESP_LOGE(TAG, "WiFi STA has no IP, abort OTA");
        goto exit;
    }

    esp_http_client_config_t http_cfg = {
        .url               = url,
        .crt_bundle_attach = use_tls ? esp_crt_bundle_attach : NULL,  /* HTTP 不走 TLS */
        .timeout_ms        = 15000,
        .keep_alive_enable = true,
        .buffer_size       = 4096,
        .buffer_size_tx    = 512,
    };
    esp_https_ota_config_t ota_cfg = {
        .http_config     = &http_cfg,
        .bulk_flash_erase = false,                   /* 按需擦除，速度快一些 */
    };

    esp_https_ota_handle_t h = NULL;
    esp_err_t err = esp_https_ota_begin(&ota_cfg, &h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ota begin failed: %s", esp_err_to_name(err));
        goto exit;
    }

    /* 2) 校验：项目名一致才允许升级 */
    esp_app_desc_t new_desc;
    err = esp_https_ota_get_img_desc(h, &new_desc);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "read image desc failed: %s", esp_err_to_name(err));
        goto fail;
    }
    const esp_app_desc_t *cur = esp_app_get_description();
    if (strncmp(new_desc.project_name, cur->project_name,
                sizeof(new_desc.project_name)) != 0) {
        ESP_LOGE(TAG, "project mismatch: server=%s local=%s",
                    new_desc.project_name, cur->project_name);
        err = ESP_ERR_INVALID_VERSION;
        goto fail;
    }
    ESP_LOGI(TAG, "upgrade %s -> %s (project %s)",
                cur->version, new_desc.version, cur->project_name);

    /* 3) 分块下载并写入 passive OTA 分区 */
    int next_log = 0;
    do {
        err = esp_https_ota_perform(h);
        int read  = esp_https_ota_get_image_len_read(h);
        int total = esp_https_ota_get_image_size(h);
        if (total > 0) {
            int pct = (int)((int64_t)read * 100 / total);
            if (pct >= next_log) {
                ESP_LOGI(TAG, "progress %d%% (%d/%d)", pct, read, total);
                next_log += 10;
            }
        }
    } while (err == ESP_ERR_HTTPS_OTA_IN_PROGRESS);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ota perform failed: %s", esp_err_to_name(err));
        goto fail;
    }
    if (!esp_https_ota_is_complete_data_received(h)) {
        ESP_LOGE(TAG, "incomplete download");
        err = ESP_FAIL;
        goto fail;
    }

    /* 4) 收尾：切换启动分区，然后必须重启 */
    err = esp_https_ota_finish(h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ota finish failed: %s", esp_err_to_name(err));
        goto exit;  /* finish 已释放 handle，不能再 abort */
    }
    ESP_LOGI(TAG, "OTA success");
    vTaskDelay(pdMS_TO_TICKS(300));
    // esp_restart();
    
    goto exit;
fail:
    esp_https_ota_abort(h);
exit:
    free(url);
    s_ota_busy = false;
    vTaskDelete(NULL);
}
esp_err_t ota_start_url(const char *url)
{
    if (!url || !url[0])
        return ESP_ERR_INVALID_ARG;
    if (!ota_url_allowed(url))
        return ESP_ERR_INVALID_ARG;
    if (s_ota_busy)
        return ESP_ERR_INVALID_STATE;

    char *copy = strdup(url);
    if (!copy)
        return ESP_ERR_NO_MEM;

    s_ota_busy = true;
    if (xTaskCreate(ota_task, "ota", OTA_TASK_STACK, copy,
                    OTA_TASK_PRIO, NULL) != pdPASS) {
        free(copy);
        s_ota_busy = false;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}