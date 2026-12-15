#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "wifi.h"
#include "board_id.h"

static const char *TAG = "wifi";
static EventGroupHandle_t s_ev;
#define GOT_IP BIT0
static bool s_want_sta;

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START && s_want_sta) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupClearBits(s_ev, GOT_IP);
        if (s_want_sta) {
            wifi_event_sta_disconnected_t *d = data;
            ESP_LOGW(TAG, "disconnected (reason %d), retrying", d ? d->reason : -1);
            esp_wifi_connect();
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = data;
        ESP_LOGI(TAG, "online, ip " IPSTR, IP2STR(&e->ip_info.ip));
        xEventGroupSetBits(s_ev, GOT_IP);
    }
}

void wifi_init_all(void)
{
    s_ev = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));   // the network lives in our own NVS namespace
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL);
}

bool wifi_connect_sta(const char *ssid, const char *pass, int timeout_ms)
{
    static bool started;
    if (started) {                                // already joining (and retrying on its own): just wait
        return xEventGroupWaitBits(s_ev, GOT_IP, pdFALSE, pdTRUE, pdMS_TO_TICKS(timeout_ms)) & GOT_IP;
    }
    started = true;
    wifi_config_t wc = { 0 };
    strlcpy((char *) wc.sta.ssid, ssid, sizeof(wc.sta.ssid));
    strlcpy((char *) wc.sta.password, pass, sizeof(wc.sta.password));
    wc.sta.threshold.authmode = pass[0] ? WIFI_AUTH_WPA_PSK : WIFI_AUTH_OPEN;
    wc.sta.pmf_cfg.capable = true;
    wc.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;   // an iPhone hotspot can sit on any 2.4 GHz channel
    s_want_sta = true;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wc));
    ESP_ERROR_CHECK(esp_wifi_start());
    esp_wifi_set_ps(WIFI_PS_NONE);                // no power save: clicks arrive without radio-sleep delay
    ESP_LOGI(TAG, "joining \"%s\"", ssid);
    EventBits_t b = xEventGroupWaitBits(s_ev, GOT_IP, pdFALSE, pdTRUE, pdMS_TO_TICKS(timeout_ms));
    return b & GOT_IP;
}

bool wifi_sta_up(void) { return xEventGroupGetBits(s_ev) & GOT_IP; }

int wifi_rssi(void)
{
    wifi_ap_record_t ap;
    return esp_wifi_sta_get_ap_info(&ap) == ESP_OK ? ap.rssi : 0;
}

void wifi_start_setup_ap(char *name_out, int n)
{
    char id[8];
    board_id_short(id);
    snprintf(name_out, n, "PhoneDesk-Clicker-%s", id + 3);
    wifi_config_t ac = { 0 };
    strlcpy((char *) ac.ap.ssid, name_out, sizeof(ac.ap.ssid));
    ac.ap.ssid_len = strlen(name_out);
    ac.ap.channel = 6;
    ac.ap.max_connection = 2;
    ac.ap.authmode = WIFI_AUTH_OPEN;              // only up in setup mode (first start, or BOOT held)
    s_want_sta = false;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));   // STA too, so the page can list nearby networks
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ac));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_LOGI(TAG, "setup Wi-Fi \"%s\" is up: open http://192.168.4.1", name_out);
}

int wifi_scan_names(char names[][33], int max)
{
    wifi_scan_config_t sc = { 0 };
    if (esp_wifi_scan_start(&sc, true) != ESP_OK) {
        return 0;
    }
    uint16_t n = 20;
    wifi_ap_record_t recs[20];
    if (esp_wifi_scan_get_ap_records(&n, recs) != ESP_OK) {
        return 0;
    }
    int out = 0;
    for (int i = 0; i < n && out < max; i++) {
        if (!recs[i].ssid[0]) {
            continue;
        }
        bool dup = false;
        for (int j = 0; j < out; j++) {
            dup |= !strcmp(names[j], (char *) recs[i].ssid);
        }
        if (!dup) {
            strlcpy(names[out++], (char *) recs[i].ssid, 33);
        }
    }
    return out;
}
