#include <string.h>
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_websocket_client.h"
#include "cJSON.h"
#include "config.h"
#include "mouse.h"
#include "wifi.h"
#include "link.h"
#include "board_id.h"
#include "ota.h"

static const char *TAG = "link";

// ---- pairing --------------------------------------------------------------------------------------------------
static char s_resp[512];
static int s_resp_len;

static esp_err_t http_ev(esp_http_client_event_t *e)
{
    if (e->event_id == HTTP_EVENT_ON_DATA && s_resp_len + e->data_len < (int) sizeof(s_resp)) {
        memcpy(s_resp + s_resp_len, e->data, e->data_len);
        s_resp_len += e->data_len;
    }
    return ESP_OK;
}

pair_result_t link_pair(void)
{
    char url[128];
    snprintf(url, sizeof(url), "https://%s/api/clickers/pair", g_cfg.host);
    cJSON *b = cJSON_CreateObject();
    cJSON_AddStringToObject(b, "code", g_cfg.code);
    cJSON_AddStringToObject(b, "fw", PD_FW_VERSION);
    char id[13];
    board_id_full(id);
    cJSON_AddStringToObject(b, "board", id);
    char *body = cJSON_PrintUnformatted(b);
    cJSON_Delete(b);

    esp_http_client_config_t hc = { .url = url, .method = HTTP_METHOD_POST, .event_handler = http_ev,
                                    .crt_bundle_attach = esp_crt_bundle_attach, .timeout_ms = 15000 };
    esp_http_client_handle_t c = esp_http_client_init(&hc);
    esp_http_client_set_header(c, "Content-Type", "application/json");
    esp_http_client_set_post_field(c, body, strlen(body));
    s_resp_len = 0;
    esp_err_t err = esp_http_client_perform(c);
    int status = esp_http_client_get_status_code(c);
    esp_http_client_cleanup(c);
    free(body);
    s_resp[s_resp_len] = 0;
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "pairing: no answer from %s (%s)", g_cfg.host, esp_err_to_name(err));
        return PAIR_NETWORK;
    }
    if (status == 400 || status == 404 || status == 422) {
        ESP_LOGW(TAG, "pairing refused (%d): %s", status, s_resp);
        return PAIR_REJECTED;
    }
    if (status != 200) {
        ESP_LOGW(TAG, "pairing: HTTP %d", status);
        return PAIR_NETWORK;            // 429 / 5xx: try again later with the same code
    }
    cJSON *j = cJSON_Parse(s_resp);
    cJSON *t = j ? cJSON_GetObjectItem(j, "token") : NULL;
    cJSON *n = j ? cJSON_GetObjectItem(j, "device_name") : NULL;
    if (!cJSON_IsString(t)) {
        cJSON_Delete(j);
        return PAIR_NETWORK;
    }
    strlcpy(g_cfg.token, t->valuestring, sizeof(g_cfg.token));
    g_cfg.code[0] = 0;
    g_cfg.note[0] = 0;
    config_save();
    ESP_LOGI(TAG, "paired with \"%s\"", cJSON_IsString(n) ? n->valuestring : "?");
    cJSON_Delete(j);
    return PAIR_OK;
}

// ---- the live link --------------------------------------------------------------------------------------------
static esp_websocket_client_handle_t s_ws;
static volatile bool s_revoked;
static int s_refused;
static char s_frame[1024];

static void send_json(cJSON *o)
{
    char *s = cJSON_PrintUnformatted(o);
    if (s && s_ws && esp_websocket_client_is_connected(s_ws)) {
        esp_websocket_client_send_text(s_ws, s, strlen(s), pdMS_TO_TICKS(1000));
    }
    free(s);
    cJSON_Delete(o);
}

static void send_hello(void)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "op", "hello");
    cJSON_AddStringToObject(o, "fw", PD_FW_VERSION);
    cJSON_AddStringToObject(o, "mode", "abs");
    char id[13];
    board_id_full(id);
    cJSON_AddStringToObject(o, "board", id);
    cJSON_AddBoolToObject(o, "usb", mouse_usb_ready());
    cJSON_AddNumberToObject(o, "buttons", 8);          // 2..8 can be given jobs in AssistiveTouch
    cJSON_AddBoolToObject(o, "swipe", true);
    cJSON_AddBoolToObject(o, "keyboard", true);        // takes {"op":"kb"} and {"op":"type"}
    cJSON_AddBoolToObject(o, "ota", true);             // takes {"op":"ota","url":...}
    send_json(o);
}

static void ota_report(const char *state, int pct, const char *msg)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "op", "ota");
    cJSON_AddStringToObject(o, "state", state);
    cJSON_AddNumberToObject(o, "pct", pct);
    if (msg) {
        cJSON_AddStringToObject(o, "msg", msg);
    }
    send_json(o);
}

static void send_state(void)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "op", "state");
    cJSON_AddBoolToObject(o, "held", mouse_held());
    cJSON_AddNumberToObject(o, "rssi", wifi_rssi());
    cJSON_AddBoolToObject(o, "usb", mouse_usb_ready());
    send_json(o);
}

static int num(cJSON *j, const char *k, bool *ok)
{
    cJSON *v = cJSON_GetObjectItem(j, k);
    if (!cJSON_IsNumber(v)) {
        *ok = false;
        return 0;
    }
    return v->valueint;
}

static void handle(const char *txt)
{
    cJSON *j = cJSON_Parse(txt);
    if (!j) {
        return;
    }
    cJSON *opj = cJSON_GetObjectItem(j, "op");
    const char *op = cJSON_IsString(opj) ? opj->valuestring : "";
    bool ok = true;
    int x = num(j, "x", &ok), y = num(j, "y", &ok);
    if (!strcmp(op, "move") && ok) {
        mouse_move(x, y);
    } else if (!strcmp(op, "down") && ok) {
        mouse_down(x, y);
    } else if (!strcmp(op, "up")) {
        mouse_up(ok, x, y);
    } else if (!strcmp(op, "hold")) {
        mouse_keepalive();
    } else if (!strcmp(op, "button")) {
        bool bok = true;
        int n = num(j, "n", &bok);
        if (bok) {
            mouse_button(n);
        }
    } else if (!strcmp(op, "swipe")) {
        bool sok = true;
        int x1 = num(j, "x1", &sok), y1 = num(j, "y1", &sok), x2 = num(j, "x2", &sok), y2 = num(j, "y2", &sok);
        int ms = num(j, "ms", &sok);
        if (sok && !mouse_held()) {
            mouse_swipe(x1, y1, x2, y2, ms);
        }
    } else if (!strcmp(op, "kb")) {
        bool kok = true;
        int mod = num(j, "mod", &kok), code = num(j, "code", &kok);
        if (kok && code > 0 && code < 0xE8) {
            kb_tap((uint8_t) (mod & 0xFF), (uint8_t) code);
        }
    } else if (!strcmp(op, "type")) {
        cJSON *t = cJSON_GetObjectItem(j, "text");
        if (cJSON_IsString(t) && !kb_type(t->valuestring)) {
            cJSON *o = cJSON_CreateObject();
            cJSON_AddStringToObject(o, "op", "log");
            cJSON_AddStringToObject(o, "line", "typing queue full: some text was not typed");
            send_json(o);
        }
    } else if (!strcmp(op, "ota")) {
        cJSON *u = cJSON_GetObjectItem(j, "url");
        if (!cJSON_IsString(u) || !ota_start(u->valuestring, ota_report)) {
            ota_report("failed", 0, ota_running() ? "an update is already running" : "link refused (not a phonedesk-clicker release)");
        }
    } else if (!strcmp(op, "wheel")) {
        bool wok = true;
        int v = num(j, "v", &wok);
        if (wok) {
            mouse_wheel(v);
        }
    }
    // "rel" / "home" are for relative-mouse boards; this one is absolute and ignores them.
    cJSON_Delete(j);
}

static void ws_ev(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    esp_websocket_event_data_t *d = data;
    switch (id) {
    case WEBSOCKET_EVENT_CONNECTED:
        ESP_LOGI(TAG, "connected to PhoneDesk");
        s_refused = 0;
        ota_mark_good();          // a new firmware that reaches PhoneDesk is kept (otherwise rolled back)
        send_hello();
        break;
    case WEBSOCKET_EVENT_ERROR:
        // A token PhoneDesk no longer knows is refused at the handshake (HTTP 403): three in a row => unpaired.
        if (d && (d->error_handle.esp_ws_handshake_status_code == 403 || d->error_handle.esp_ws_handshake_status_code == 401)) {
            if (++s_refused >= 3) {
                s_revoked = true;
            }
        }
        mouse_release("link to PhoneDesk lost");
        break;
    case WEBSOCKET_EVENT_DISCONNECTED:
        mouse_release("link to PhoneDesk lost");
        break;
    case WEBSOCKET_EVENT_DATA:
        if (d->op_code == 0x08 && d->data_len >= 2) {          // close frame: 4401 = this token no longer works
            int code = ((uint8_t) d->data_ptr[0] << 8) | (uint8_t) d->data_ptr[1];
            ESP_LOGW(TAG, "server closed the link (%d)", code);
            mouse_release("link closed");
            if (code == 4401) {
                s_revoked = true;
            }
        } else if (d->op_code == 0x01 || d->op_code == 0x00) {
            // Messages are tiny; assemble the rare fragmented one.
            if (d->payload_offset + d->data_len < (int) sizeof(s_frame)) {
                memcpy(s_frame + d->payload_offset, d->data_ptr, d->data_len);
                if (d->payload_offset + d->data_len >= d->payload_len) {
                    s_frame[d->payload_len] = 0;
                    handle(s_frame);
                }
            }
        }
        break;
    default:
        break;
    }
}

void link_run(void)
{
    char uri[128], hdr[160];
    snprintf(uri, sizeof(uri), "wss://%s/ws/clicker", g_cfg.host);
    snprintf(hdr, sizeof(hdr), "Authorization: Bearer %s\r\n", g_cfg.token);   // never in the URL
    esp_websocket_client_config_t wc = {
        .uri = uri,
        .headers = hdr,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .reconnect_timeout_ms = 2000,
        .network_timeout_ms = 10000,
        .ping_interval_sec = 10,
        .buffer_size = 1024,
        .task_stack = 6144,
    };
    s_revoked = false;
    s_refused = 0;
    s_ws = esp_websocket_client_init(&wc);
    esp_websocket_register_events(s_ws, WEBSOCKET_EVENT_ANY, ws_ev, NULL);
    esp_websocket_client_start(s_ws);

    bool last_usb = mouse_usb_ready();
    int tick = 0;
    while (!s_revoked) {
        vTaskDelay(pdMS_TO_TICKS(250));
        bool usb = mouse_usb_ready();
        // Every 10 s (the server marks a board offline after 40 s of silence), and at once when the cable changes.
        if (usb != last_usb || ++tick >= 40) {
            last_usb = usb;
            tick = 0;
            send_state();
        }
    }
    esp_websocket_client_stop(s_ws);
    esp_websocket_client_destroy(s_ws);
    s_ws = NULL;
}
