#include "wifi.h"
#include "common.h"
#include "level.h"

#include <stdio.h>
#include <string.h>

#include "esp_wifi.h"
#include "esp_netif.h"

#define CLW_SCAN_MAX 16

static void claw_wifi_status(void* pf, claw_toolparameter* inputs,
                             unsigned int size, char* output, unsigned int limit)
{
    LEVEL_GUARD(pf, "WiFi", output, limit);
    claw_tool_out_clear(output, limit);
    (void)pf; (void)inputs; (void)size;

    wifi_mode_t mode;
    if (esp_wifi_get_mode(&mode) != ESP_OK) {
        snprintf(output, limit, "wifi not initialized");
        return;
    }

    const char* ms;
    switch (mode) {
        case WIFI_MODE_STA:  ms = "station (STA)"; break;
        case WIFI_MODE_AP:   ms = "access point (AP)"; break;
        case WIFI_MODE_APSTA: ms = "AP+STA"; break;
        case WIFI_MODE_NULL: ms = "off"; break;
        default:             ms = "unknown"; break;
    }
    claw_tool_cat(output, limit, "mode: %s\n", ms);

    if (mode == WIFI_MODE_STA || mode == WIFI_MODE_APSTA) {
        wifi_ap_record_t ap;
        if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
            claw_tool_cat(output, limit, "ssid: %.*s\n",
                          (int)sizeof(ap.ssid), (char*)ap.ssid);
            claw_tool_cat(output, limit, "rssi: %d dBm\n", ap.rssi);
        } else {
            claw_tool_cat(output, limit, "ssid: (not connected)\n");
        }

        esp_netif_t* n = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
        if (n) {
            esp_netif_ip_info_t ip;
            if (esp_netif_get_ip_info(n, &ip) == ESP_OK) {
                char buf[16];
                esp_ip4addr_ntoa(&ip.ip, buf, sizeof(buf));
                claw_tool_cat(output, limit, "ip: %s\n", buf);
                esp_ip4addr_ntoa(&ip.netmask, buf, sizeof(buf));
                claw_tool_cat(output, limit, "mask: %s\n", buf);
                esp_ip4addr_ntoa(&ip.gw, buf, sizeof(buf));
                claw_tool_cat(output, limit, "gw: %s\n", buf);
            }
        }
    }

    if (output[0] == '\0')
        snprintf(output, limit, "no info available");
}

static void claw_wifi_scan(void* pf, claw_toolparameter* inputs,
                           unsigned int size, char* output, unsigned int limit)
{
    LEVEL_GUARD(pf, "WiFi", output, limit);
    claw_tool_out_clear(output, limit);
    (void)pf; (void)inputs; (void)size;

    wifi_mode_t mode;
    if (esp_wifi_get_mode(&mode) != ESP_OK) {
        snprintf(output, limit, "wifi not initialized");
        return;
    }
    if (mode != WIFI_MODE_STA && mode != WIFI_MODE_APSTA) {
        snprintf(output, limit, "scan requires STA or AP+STA mode");
        return;
    }

    if (esp_wifi_scan_start(NULL, true) != ESP_OK) {
        snprintf(output, limit, "scan start failed (busy?)");
        return;
    }

    uint16_t num = 0;
    esp_wifi_scan_get_ap_num(&num);
    if (num == 0) {
        snprintf(output, limit, "no AP found");
        return;
    }

    uint16_t cap = num > CLW_SCAN_MAX ? CLW_SCAN_MAX : num;
    wifi_ap_record_t* recs = calloc(cap, sizeof(*recs));
    if (!recs) {
        snprintf(output, limit, "out of memory");
        return;
    }
    if (esp_wifi_scan_get_ap_records(&cap, recs) != ESP_OK) {
        free(recs);
        snprintf(output, limit, "failed to get scan results");
        return;
    }

    for (uint16_t i = 0; i < cap; i++) {
        claw_tool_cat(output, limit, "%s | rssi %d | %s\n",
                      (char*)recs[i].ssid, recs[i].rssi,
                      (recs[i].authmode == WIFI_AUTH_OPEN) ? "open" : "secured");
    }
    free(recs);
}

/* ------------------------------------------------------------------ */

static const claw_tool tools[] = {
    {
        .name = "wifi_status",
        .description = "Report current WiFi mode, SSID, RSSI and IP address",
        .parameters = "{\"type\":\"object\",\"properties\":{}}",
        .tool = claw_wifi_status,
    },
    {
        .name = "scan_ap",
        .description = "Scan nearby WiFi access points and list SSID, RSSI and security (max 16)",
        .parameters = "{\"type\":\"object\",\"properties\":{}}",
        .tool = claw_wifi_scan,
    },
};

static const claw_toolkit tk = {
    .count = sizeof(tools) / sizeof(tools[0]),
    .name = "WiFi",
    .tools = tools,
};

char toolkit_wifi_register(void)
{
    return claw_toolkit_register(&tk);
}
