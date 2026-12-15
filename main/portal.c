#include <string.h>
#include <ctype.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "lwip/sockets.h"
#include "config.h"
#include "wifi.h"
#include "board_id.h"

static const char *TAG = "setup";
static char s_names[16][33];
static int s_n;
static char s_ap[40];

// ---- captive DNS: every name resolves to us, so the phone shows the setup page on its own -------------------
static void dns_task(void *arg)
{
    (void) arg;
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(53), .sin_addr.s_addr = htonl(INADDR_ANY) };
    bind(s, (struct sockaddr *) &a, sizeof(a));
    uint8_t buf[512];
    while (1) {
        struct sockaddr_in from;
        socklen_t fl = sizeof(from);
        int n = recvfrom(s, buf, sizeof(buf) - 16, 0, (struct sockaddr *) &from, &fl);
        if (n < 12) {
            continue;
        }
        buf[2] = 0x81; buf[3] = 0x80;              // response, recursion available, no error
        buf[6] = 0; buf[7] = 1;                    // one answer
        buf[8] = buf[9] = buf[10] = buf[11] = 0;
        uint8_t ans[] = { 0xC0, 0x0C, 0, 1, 0, 1, 0, 0, 0, 30, 0, 4, 192, 168, 4, 1 };
        memcpy(buf + n, ans, sizeof(ans));
        sendto(s, buf, n + sizeof(ans), 0, (struct sockaddr *) &from, fl);
    }
}

// ---- the page -------------------------------------------------------------------------------------------------
static void esc(httpd_req_t *r, const char *s)
{
    char out[8];
    for (; *s; s++) {
        const char *e = *s == '<' ? "&lt;" : *s == '>' ? "&gt;" : *s == '&' ? "&amp;" : *s == '"' ? "&quot;" : NULL;
        if (e) {
            httpd_resp_sendstr_chunk(r, e);
        } else {
            out[0] = *s; out[1] = 0;
            httpd_resp_sendstr_chunk(r, out);
        }
    }
}

static esp_err_t page(httpd_req_t *r)
{
    httpd_resp_set_type(r, "text/html; charset=utf-8");
    httpd_resp_sendstr_chunk(r,
        "<!doctype html><meta name=viewport content='width=device-width,initial-scale=1'><title>PhoneDesk Clicker</title>"
        "<style>body{font:16px system-ui,sans-serif;max-width:420px;margin:20px auto;padding:0 14px;color:#111}"
        "label{display:block;margin:14px 0 4px;font-weight:600}input{width:100%;box-sizing:border-box;padding:10px;font-size:16px;"
        "border:1px solid #bbb;border-radius:8px}button{margin-top:18px;width:100%;padding:12px;font-size:17px;border:0;"
        "border-radius:8px;background:#2563eb;color:#fff}.n{background:#fee2e2;color:#991b1b;padding:10px;border-radius:8px}"
        ".h{color:#555;font-size:14px}</style><h2>PhoneDesk Clicker</h2>");
    char id[8];
    board_id_short(id);
    httpd_resp_sendstr_chunk(r, "<p class=h>Board ID: <b>");
    httpd_resp_sendstr_chunk(r, id);
    httpd_resp_sendstr_chunk(r, "</b> (also on the iPhone's PhoneDesk page once paired)</p>");
    if (g_cfg.note[0]) {
        httpd_resp_sendstr_chunk(r, "<p class=n>");
        esc(r, g_cfg.note);
        httpd_resp_sendstr_chunk(r, "</p>");
    }
    httpd_resp_sendstr_chunk(r, "<form method=post action=/save><label>iPhone hotspot name</label><input name=ssid list=nets required value=\"");
    esc(r, g_cfg.ssid);
    httpd_resp_sendstr_chunk(r, "\"><datalist id=nets>");
    for (int i = 0; i < s_n; i++) {
        httpd_resp_sendstr_chunk(r, "<option value=\"");
        esc(r, s_names[i]);
        httpd_resp_sendstr_chunk(r, "\">");
    }
    httpd_resp_sendstr_chunk(r,
        "</datalist><p class=h>On the iPhone: Settings &gt; Personal Hotspot &gt; Allow Others to Join, and turn on "
        "Maximize Compatibility.</p><label>Hotspot password</label><input name=pass type=password autocomplete=off>"
        "<label>Code from the website</label><input name=code placeholder='ABC-123' autocapitalize=characters autocomplete=off");
    if (!g_cfg.token[0]) {
        httpd_resp_sendstr_chunk(r, " required");
    }
    httpd_resp_sendstr_chunk(r,
        "><p class=h>On PhoneDesk, open this iPhone and click <b>Pair ESP32</b>.");
    if (g_cfg.token[0]) {
        httpd_resp_sendstr_chunk(r, " This board is already paired: leave it empty to keep that.");
    }
    httpd_resp_sendstr_chunk(r, "</p><button>Save and connect</button></form>");
    httpd_resp_sendstr_chunk(r, NULL);
    return ESP_OK;
}

static int hexv(char c) { return isdigit((int) c) ? c - '0' : (tolower((int) c) - 'a' + 10) & 15; }

static void form_get(const char *body, const char *key, char *out, size_t n)
{
    out[0] = 0;
    size_t kl = strlen(key);
    for (const char *p = body; p && *p; p = strchr(p, '&') ? strchr(p, '&') + 1 : NULL) {
        if (!strncmp(p, key, kl) && p[kl] == '=') {
            const char *v = p + kl + 1;
            size_t o = 0;
            while (*v && *v != '&' && o + 1 < n) {
                if (*v == '+') { out[o++] = ' '; v++; }
                else if (*v == '%' && v[1] && v[2]) { out[o++] = (char) (hexv(v[1]) * 16 + hexv(v[2])); v += 3; }
                else { out[o++] = *v++; }
            }
            out[o] = 0;
            return;
        }
    }
}

static void restart_soon(void *arg) { (void) arg; vTaskDelay(pdMS_TO_TICKS(1500)); esp_restart(); }

static esp_err_t save(httpd_req_t *r)
{
    char body[512];
    int len = r->content_len < (int) sizeof(body) - 1 ? r->content_len : (int) sizeof(body) - 1;
    int got = 0;
    while (got < len) {
        int k = httpd_req_recv(r, body + got, len - got);
        if (k <= 0) {
            return ESP_FAIL;
        }
        got += k;
    }
    body[got] = 0;
    char ssid[33], pass[65], code[16];
    form_get(body, "ssid", ssid, sizeof(ssid));
    form_get(body, "pass", pass, sizeof(pass));
    form_get(body, "code", code, sizeof(code));
    if (!ssid[0] || (!code[0] && !g_cfg.token[0])) {
        config_set_note("Fill in the hotspot name and the code.");
        httpd_resp_set_status(r, "303 See Other");
        httpd_resp_set_hdr(r, "Location", "/");
        return httpd_resp_send(r, NULL, 0);
    }
    strlcpy(g_cfg.ssid, ssid, sizeof(g_cfg.ssid));
    strlcpy(g_cfg.pass, pass, sizeof(g_cfg.pass));
    if (code[0]) {
        strlcpy(g_cfg.code, code, sizeof(g_cfg.code));
        g_cfg.token[0] = 0;                        // a new code means a new pairing
    }
    g_cfg.note[0] = 0;
    config_save();
    httpd_resp_set_type(r, "text/html; charset=utf-8");
    httpd_resp_sendstr(r, "<!doctype html><meta name=viewport content='width=device-width,initial-scale=1'>"
                          "<p style='font:17px system-ui;margin:30px'>Saved. The board restarts and joins the hotspot. "
                          "Within a minute the iPhone's page on PhoneDesk should show <b>Control: ready</b>.</p>");
    xTaskCreate(restart_soon, "restart", 2048, NULL, 5, NULL);
    return ESP_OK;
}

static esp_err_t to_root(httpd_req_t *r, httpd_err_code_t e)
{
    (void) e;
    httpd_resp_set_status(r, "302 Found");
    httpd_resp_set_hdr(r, "Location", "http://192.168.4.1/");
    return httpd_resp_send(r, NULL, 0);
}

void portal_run(void)
{
    wifi_start_setup_ap(s_ap, sizeof(s_ap));
    s_n = wifi_scan_names(s_names, 16);
    xTaskCreate(dns_task, "dns", 3072, NULL, 4, NULL);
    httpd_handle_t srv = NULL;
    httpd_config_t hc = HTTPD_DEFAULT_CONFIG();
    hc.lru_purge_enable = true;
    ESP_ERROR_CHECK(httpd_start(&srv, &hc));
    httpd_uri_t root = { .uri = "/", .method = HTTP_GET, .handler = page };
    httpd_uri_t sv = { .uri = "/save", .method = HTTP_POST, .handler = save };
    httpd_register_uri_handler(srv, &root);
    httpd_register_uri_handler(srv, &sv);
    httpd_register_err_handler(srv, HTTPD_404_NOT_FOUND, to_root);
    ESP_LOGI(TAG, "join Wi-Fi \"%s\" and open http://192.168.4.1", s_ap);
    int64_t until = esp_timer_get_time() + 15LL * 60 * 1000000;
    while (esp_timer_get_time() < until) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    ESP_LOGI(TAG, "setup timed out, restarting");
    esp_restart();
}
