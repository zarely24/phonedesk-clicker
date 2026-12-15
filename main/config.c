#include <string.h>
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_log.h"
#include "config.h"

pd_config_t g_cfg;
static const char *NS = "pdclick";

static void get(nvs_handle_t h, const char *k, char *out, size_t n)
{
    size_t len = n;
    if (nvs_get_str(h, k, out, &len) != ESP_OK) {
        out[0] = 0;
    }
}

void config_load(void)
{
    memset(&g_cfg, 0, sizeof(g_cfg));
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) == ESP_OK) {
        get(h, "ssid", g_cfg.ssid, sizeof(g_cfg.ssid));
        get(h, "pass", g_cfg.pass, sizeof(g_cfg.pass));
        get(h, "code", g_cfg.code, sizeof(g_cfg.code));
        get(h, "token", g_cfg.token, sizeof(g_cfg.token));
        get(h, "host", g_cfg.host, sizeof(g_cfg.host));
        get(h, "note", g_cfg.note, sizeof(g_cfg.note));
        nvs_close(h);
    }
    if (!g_cfg.host[0]) {
        strlcpy(g_cfg.host, CONFIG_PD_SERVER_HOST, sizeof(g_cfg.host));
    }
}

void config_save(void)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) {
        ESP_LOGE("config", "cannot open NVS");
        return;
    }
    nvs_set_str(h, "ssid", g_cfg.ssid);
    nvs_set_str(h, "pass", g_cfg.pass);
    nvs_set_str(h, "code", g_cfg.code);
    nvs_set_str(h, "token", g_cfg.token);
    nvs_set_str(h, "host", g_cfg.host);
    nvs_set_str(h, "note", g_cfg.note);
    nvs_commit(h);
    nvs_close(h);
}

void config_set_note(const char *msg)
{
    strlcpy(g_cfg.note, msg ? msg : "", sizeof(g_cfg.note));
    config_save();
}
