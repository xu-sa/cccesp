#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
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
static portMUX_TYPE s_ota_mux = portMUX_INITIALIZER_UNLOCKED;

static void ota_msg(char *msg, size_t msg_size, const char *fmt, ...)
{
    if (!msg || !msg_size) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, msg_size, fmt, ap);
    va_end(ap);
}

static bool ota_claim(void)
{
    bool ok = false;
    taskENTER_CRITICAL(&s_ota_mux);
    if (!s_ota_busy) {
        s_ota_busy = true;
        ok = true;
    }
    taskEXIT_CRITICAL(&s_ota_mux);
    return ok;
}

static void ota_release(void)
{
    taskENTER_CRITICAL(&s_ota_mux);
    s_ota_busy = false;
    taskEXIT_CRITICAL(&s_ota_mux);
}

bool ota_url_is_allowed(const char *url)
{
    if (!url) return false;
    if (strncmp(url, "https://", 8) == 0)
        return true;
#if CONFIG_CLAWBOT_OTA_ALLOW_HTTP
    if (strncmp(url, "http://", 7) == 0)
        return true;
#endif
    return false;
}

bool ota_is_busy(void)
{
    bool busy;
    taskENTER_CRITICAL(&s_ota_mux);
    busy = s_ota_busy;
    taskEXIT_CRITICAL(&s_ota_mux);
    return busy;
}

esp_err_t ota_switch_boot_partition(void)
{
    if (!ota_claim())
        return ESP_ERR_INVALID_STATE;

    const esp_partition_t *running = esp_ota_get_running_partition();
    if (!running) {
        ota_release();
        return ESP_ERR_NOT_FOUND;
    }

    const esp_partition_t *other = esp_ota_get_next_update_partition(running);
    if (!other || other == running) {
        ota_release();
        return ESP_ERR_NOT_FOUND;
    }

    /* 不再额外比较 project_name/version，直接交给 IDF 设置下次启动分区 */
    esp_err_t err = esp_ota_set_boot_partition(other);
    ota_release();
    return err;
}

/* 假定调用者已通过 ota_claim() 占用了 OTA（s_ota_busy 已置位） */
static esp_err_t ota_download_locked(const char *url, volatile const char *cancelled,
                                     char *msg, size_t msg_size)
{
    esp_err_t err = ESP_OK;
    esp_https_ota_handle_t h = NULL;
    esp_app_desc_t new_desc;
    const esp_app_desc_t *cur = esp_app_get_description();

    /* 1) 确认 STA 已拿到 IP */
    esp_netif_t *sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t ip;
    if (!sta || esp_netif_get_ip_info(sta, &ip) != ESP_OK || ip.ip.addr == 0) {
        ESP_LOGE(TAG, "WiFi STA has no IP, abort OTA");
        ota_msg(msg, msg_size, "WiFi STA has no IP, abort OTA");
        err = ESP_ERR_INVALID_STATE;
        goto done;
    }

    bool use_tls = (strncmp(url, "https://", 8) == 0);
    esp_http_client_config_t http_cfg = {
        .url               = url,
        .crt_bundle_attach = use_tls ? esp_crt_bundle_attach : NULL,  /* HTTP 不走 TLS */
        .timeout_ms        = 15000,
        .keep_alive_enable = true,
        .buffer_size       = 4096,
        .buffer_size_tx    = 512,
    };
    esp_https_ota_config_t ota_cfg = {
        .http_config      = &http_cfg,
        .bulk_flash_erase = false,                   /* 按需擦除，速度快一些 */
    };

    err = esp_https_ota_begin(&ota_cfg, &h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ota begin failed: %s", esp_err_to_name(err));
        ota_msg(msg, msg_size, "ota begin failed: %s", esp_err_to_name(err));
        goto done;
    }

    /* 2) 校验：项目名一致才允许升级 */
    err = esp_https_ota_get_img_desc(h, &new_desc);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "read image desc failed: %s", esp_err_to_name(err));
        ota_msg(msg, msg_size, "read image desc failed: %s", esp_err_to_name(err));
        goto abort;
    }
    if (cancelled && *cancelled) {
        ESP_LOGW(TAG, "OTA cancelled before download");
        ota_msg(msg, msg_size, "OTA cancelled");
        err = ESP_ERR_INVALID_STATE;
        goto abort;
    }
    if (strncmp(new_desc.project_name, cur->project_name,
                sizeof(new_desc.project_name)) != 0) {
        ESP_LOGE(TAG, "project mismatch: server=%s local=%s",
                    new_desc.project_name, cur->project_name);
        ota_msg(msg, msg_size, "project mismatch: server=%.32s local=%.32s",
                new_desc.project_name, cur->project_name);
        err = ESP_ERR_INVALID_VERSION;
        goto abort;
    }
    ESP_LOGI(TAG, "upgrade %s -> %s (project %s)",
                cur->version, new_desc.version, cur->project_name);

    /* 3) 分块下载并写入 passive OTA 分区 */
    int next_log = 0;
    do {
        if (cancelled && *cancelled) {
            ESP_LOGW(TAG, "OTA cancelled during download");
            ota_msg(msg, msg_size, "OTA cancelled");
            err = ESP_ERR_INVALID_STATE;
            goto abort;
        }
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
        ota_msg(msg, msg_size, "ota perform failed: %s", esp_err_to_name(err));
        goto abort;
    }
    if (!esp_https_ota_is_complete_data_received(h)) {
        ESP_LOGE(TAG, "incomplete download");
        ota_msg(msg, msg_size, "incomplete download");
        err = ESP_FAIL;
        goto abort;
    }

    /* 4) 收尾：切换启动分区（finish 已释放 handle，不能再 abort） */
    err = esp_https_ota_finish(h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ota finish failed: %s", esp_err_to_name(err));
        ota_msg(msg, msg_size, "ota finish failed: %s", esp_err_to_name(err));
        goto done;
    }
    ESP_LOGI(TAG, "OTA success");
    ota_msg(msg, msg_size, "OTA upgrade %s -> %s succeeded; reboot to apply",
            cur->version, new_desc.version);
    goto done;

abort:
    if (h) esp_https_ota_abort(h);
done:
    return err;
}

static void ota_task(void *arg)
{
    char *url = (char *)arg;
    char msg[192];
    msg[0] = '\0';
    esp_err_t err = ota_download_locked(url, NULL, msg, sizeof(msg));
    if (err == ESP_OK)
        ESP_LOGI(TAG, "%s", msg);
    else
        ESP_LOGE(TAG, "%s", msg[0] ? msg : esp_err_to_name(err));
    free(url);
    ota_release();
    vTaskDelete(NULL);
}

esp_err_t ota_start_url(const char *url)
{
    if (!url || !url[0] || !ota_url_is_allowed(url))
        return ESP_ERR_INVALID_ARG;
    if (!ota_claim())
        return ESP_ERR_INVALID_STATE;

    char *copy = strdup(url);
    if (!copy) {
        ota_release();
        return ESP_ERR_NO_MEM;
    }

    if (xTaskCreate(ota_task, "ota", OTA_TASK_STACK, copy,
                    OTA_TASK_PRIO, NULL) != pdPASS) {
        free(copy);
        ota_release();
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t ota_download(const char *url, volatile const char *cancelled,
                       char *msg, size_t msg_size)
{
    if (msg && msg_size) msg[0] = '\0';
    if (!url || !url[0]) {
        ota_msg(msg, msg_size, "invalid URL");
        return ESP_ERR_INVALID_ARG;
    }
    if (!ota_url_is_allowed(url)) {
        ota_msg(msg, msg_size, "invalid URL: use https:// (or enable CONFIG_CLAWBOT_OTA_ALLOW_HTTP for http://)");
        return ESP_ERR_INVALID_ARG;
    }
    if (!ota_claim()) {
        ota_msg(msg, msg_size, "OTA already in progress");
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t err = ota_download_locked(url, cancelled, msg, msg_size);
    ota_release();
    return err;
}
