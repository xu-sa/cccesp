#ifndef SAWIFI
#define SAWIFI

#ifndef STA_SSID
#define STA_SSID "Wokwi-GUEST"//this is for using wokwi Simulation Purpose Only
#endif

#ifndef STA_PASSWORD
#define STA_PASSWORD ""
#endif

#ifndef AP_SSID
#define AP_SSID "espress32"//Name of the ESP32 AP mode
#endif

#ifndef AP_PASSWORD
#define AP_PASSWORD "88811888"//password of AP mode
#endif

//Strongly rely on event loop
void wifi_init_driver();
void handle_wifi_ip_event(void* arg, const char* event_base, int32_t event_id, void* event_data);
void wifi_shut_down();//shut down whatever mode is on
void wifi_sta_mode(const char* ssid, const char* pass);
void wifi_sta_auto(void);   /* use the STA config saved in NVS (no args needed) */
void wifi_ap_mode();

#endif