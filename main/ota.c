// SPDX-License-Identifier: Apache-2.0
// Follows ESP-IDF's examples/system/ota/advanced_https_ota (Apache-2.0): esp_https_ota_begin / perform / finish,
// with app rollback: the new image boots "pending verify" and must call esp_ota_mark_app_valid_cancel_rollback().
#include <string.h>
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_ota_ops.h"
#include "esp_https_ota.h"
#include "esp_crt_bundle.h"
#include "ota.h"
#include "mouse.h"

static const char *TAG = "ota";

// Only this project's own GitHub releases are installed, whatever the message says.
#define OTA_URL_PREFIX "https://github.com/zarely24/phonedesk-clicker/releases/download/"

static volatile bool s_running;
static char s_url[256];
static ota_report_fn s_report;

static void report(const char *state, int pct, const char *msg)
{
    ESP_LOGI(TAG, "%s %d%% %s", state, pct, msg ? msg : "");
    if (s_report) {
        s_report(state, pct, msg);
    }
}

static void ota_task(void *arg)
{
    (void) arg;
    mouse_release("firmware update");
    esp_http_client_config_t http = {
        .url = s_url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 20000,
        .keep_alive_enable = true,
        .buffer_size = 4096,          // GitHub answers with a long redirect (Location) to its download host
        .buffer_size_tx = 2048,
        .max_redirection_count = 5,
    };
    esp_https_ota_config_t cfg = { .http_config = &http };
    esp_https_ota_handle_t h = NULL;
    esp_err_t err = esp_https_ota_begin(&cfg, &h);
    if (err != ESP_OK) {
        report("failed", 0, esp_err_to_name(err));
        goto done;
    }
    esp_app_desc_t desc;
    if (esp_https_ota_get_img_desc(h, &desc) == ESP_OK) {
        ESP_LOGI(TAG, "installing %s %s", desc.project_name, desc.version);
    }
    int size = esp_https_ota_get_image_size(h), last = -1;
    report("downloading", 0, NULL);
    while ((err = esp_https_ota_perform(h)) == ESP_ERR_HTTPS_OTA_IN_PROGRESS) {
        int got = esp_https_ota_get_image_len_read(h);
        int pct = size > 0 ? (int) ((int64_t) got * 100 / size) : 0;
        if (pct / 10 != last / 10) {
            last = pct;
            report("downloading", pct, NULL);
        }
    }
    if (err != ESP_OK || !esp_https_ota_is_complete_data_received(h)) {
        esp_https_ota_abort(h);
        report("failed", last < 0 ? 0 : last, err != ESP_OK ? esp_err_to_name(err) : "download cut off");
        goto done;
    }
    err = esp_https_ota_finish(h);
    if (err != ESP_OK) {
        report("failed", 100, err == ESP_ERR_OTA_VALIDATE_FAILED ? "not a valid firmware image" : esp_err_to_name(err));
        goto done;
    }
    report("restarting", 100, NULL);
    vTaskDelay(pdMS_TO_TICKS(1500));          // let the message leave
    esp_restart();
done:
    s_running = false;
    vTaskDelete(NULL);
}

bool ota_start(const char *url, ota_report_fn rep)
{
    if (s_running || !url || strncmp(url, OTA_URL_PREFIX, strlen(OTA_URL_PREFIX)) != 0 || strlen(url) >= sizeof(s_url)) {
        return false;
    }
    strlcpy(s_url, url, sizeof(s_url));
    s_report = rep;
    s_running = true;
    if (xTaskCreate(ota_task, "ota", 8192, NULL, 4, NULL) != pdPASS) {
        s_running = false;
        return false;
    }
    return true;
}

bool ota_running(void) { return s_running; }

void ota_mark_good(void)
{
    esp_ota_img_states_t st;
    const esp_partition_t *run = esp_ota_get_running_partition();
    if (run && esp_ota_get_state_partition(run, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY) {
        esp_ota_mark_app_valid_cancel_rollback();
        ESP_LOGI(TAG, "new firmware confirmed");
    }
}
