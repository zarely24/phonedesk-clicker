#include <string.h>
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_event.h"
#include "esp_wifi.h"
#include "driver/gpio.h"
#include "cJSON.h"
#include "network_provisioning/manager.h"
#include "network_provisioning/scheme_ble.h"
#include "config.h"
#include "board_id.h"
#include "link.h"
#include "ble_setup.h"

static const char *TAG = "ble_setup";
static volatile bool s_done;
static volatile bool s_ended;

// The app's first message: {"code":"K7M-2QX"} (and optionally "host"). Answer with who we are.
static esp_err_t pd_code_handler(uint32_t session_id, const uint8_t *inbuf, ssize_t inlen,
                                 uint8_t **outbuf, ssize_t *outlen, void *priv)
{
    (void) session_id; (void) priv;
    if (inbuf && inlen > 0 && inlen < 512) {
        char tmp[512];
        memcpy(tmp, inbuf, inlen);
        tmp[inlen] = 0;
        cJSON *j = cJSON_Parse(tmp);
        cJSON *c = j ? cJSON_GetObjectItem(j, "code") : NULL;
        cJSON *h = j ? cJSON_GetObjectItem(j, "host") : NULL;
        if (cJSON_IsString(c) && c->valuestring[0]) {
            strlcpy(g_cfg.code, c->valuestring, sizeof(g_cfg.code));
            g_cfg.token[0] = 0;                 // a new code means a new pairing
            ESP_LOGI(TAG, "pairing code received from the app");
        }
        if (cJSON_IsString(h) && h->valuestring[0] && strlen(h->valuestring) < sizeof(g_cfg.host)) {
            strlcpy(g_cfg.host, h->valuestring, sizeof(g_cfg.host));
        }
        cJSON_Delete(j);
    }
    char full[13], shortid[8];
    board_id_full(full);
    board_id_short(shortid);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "board", full);
    cJSON_AddStringToObject(o, "id", shortid);
    cJSON_AddStringToObject(o, "fw", PD_FW_VERSION);
    cJSON_AddBoolToObject(o, "paired", g_cfg.token[0] != 0);
    char *s = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    *outbuf = (uint8_t *) s;                     // freed by protocomm
    *outlen = s ? strlen(s) : 0;
    return s ? ESP_OK : ESP_ERR_NO_MEM;
}

static void on_prov(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    switch (id) {
    case NETWORK_PROV_WIFI_CRED_RECV: {
        wifi_sta_config_t *w = data;
        strlcpy(g_cfg.ssid, (const char *) w->ssid, sizeof(g_cfg.ssid));
        strlcpy(g_cfg.pass, (const char *) w->password, sizeof(g_cfg.pass));
        ESP_LOGI(TAG, "trying Wi-Fi \"%s\"", g_cfg.ssid);
        break;
    }
    case NETWORK_PROV_WIFI_CRED_FAIL: {
        network_prov_wifi_sta_fail_reason_t *r = data;
        ESP_LOGW(TAG, "Wi-Fi failed: %s", *r == NETWORK_PROV_WIFI_STA_AUTH_ERROR ? "wrong password" : "network not found");
        network_prov_mgr_reset_wifi_sm_state_on_failure();   // the app can try again in the same session
        break;
    }
    case NETWORK_PROV_WIFI_CRED_SUCCESS:
        ESP_LOGI(TAG, "Wi-Fi works; saving");
        g_cfg.note[0] = 0;
        config_save();
        s_done = true;
        break;
    case NETWORK_PROV_END:
        s_ended = true;
        break;
    default:
        break;
    }
}

void ble_setup_run(void)
{
    esp_event_handler_register(NETWORK_PROV_EVENT, ESP_EVENT_ANY_ID, on_prov, NULL);
    network_prov_mgr_config_t cfg = {
        .scheme = network_prov_scheme_ble,
        .scheme_event_handler = NETWORK_PROV_SCHEME_BLE_EVENT_HANDLER_FREE_BTDM,
    };
    ESP_ERROR_CHECK(network_prov_mgr_init(cfg));
    network_prov_mgr_endpoint_create("pd-code");
    char name[8];
    board_id_short(name);
    // Security 1 (X25519 + AES-CTR): the Wi-Fi password and the code never cross the air in clear. No proof of
    // possession: Bluetooth setup is only on in setup mode (first start / BOOT held), for 15 minutes.
    ESP_ERROR_CHECK(network_prov_mgr_start_provisioning(NETWORK_PROV_SECURITY_1, NULL, name, NULL));
    network_prov_mgr_endpoint_register("pd-code", pd_code_handler, NULL);
    ESP_LOGI(TAG, "Bluetooth setup is on as \"%s\": open PhoneDesk Viewer > Connect ESP32 clicker", name);

    int64_t until = esp_timer_get_time() + 15LL * 60 * 1000000;
    int pressed_ms = 0;
    int64_t done_at = 0;
    while (esp_timer_get_time() < until) {
        vTaskDelay(pdMS_TO_TICKS(100));
        if (s_done && !done_at) {
            done_at = esp_timer_get_time();
        }
        // Done once the app closed the session (or 35 s after success, whichever first).
        if (s_done && (s_ended || esp_timer_get_time() - done_at > 35LL * 1000000)) {
            break;
        }
        // A short press of BOOT (released within 2 s) switches to the web setup page instead.
        if (gpio_get_level(GPIO_NUM_0) == 0) {
            pressed_ms += 100;
        } else if (pressed_ms > 0 && pressed_ms < 2000) {
            ESP_LOGI(TAG, "BOOT pressed: switching to the web setup page");
            network_prov_mgr_stop_provisioning();
            extern void reboot_to_web_setup(void);
            reboot_to_web_setup();
        } else {
            pressed_ms = 0;
        }
    }
    if (s_done) {
        // Give the app a moment to read "joined" before the radio goes away.
        vTaskDelay(pdMS_TO_TICKS(1500));
        ESP_LOGI(TAG, "set up: restarting to pair with PhoneDesk");
    } else {
        ESP_LOGI(TAG, "Bluetooth setup timed out, restarting");
    }
    esp_restart();
}
