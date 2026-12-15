// PhoneDesk Clicker: plugged into an iPhone's port as a USB mouse, on the iPhone's own hotspot for internet,
// clicking where the PhoneDesk website says.
//
//   first start (or BOOT held 3 s)  -> setup Wi-Fi "PhoneDesk-Clicker-XXXX" + page at 192.168.4.1
//   then                            -> join the hotspot, trade the website's code for a token (once),
//                                      hold a websocket to PhoneDesk, turn its messages into mouse reports
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_attr.h"
#include "nvs_flash.h"
#include "driver/gpio.h"
#include "config.h"
#include "mouse.h"
#include "wifi.h"
#include "portal.h"
#include "link.h"
#include "board_id.h"

static const char *TAG = "main";
#define BOOT_BUTTON GPIO_NUM_0
#define SETUP_MAGIC 0x5E7095E7

static RTC_NOINIT_ATTR uint32_t s_setup_request;   // survives esp_restart(): "come back in setup mode"

static bool boot_held(void) { return gpio_get_level(BOOT_BUTTON) == 0; }

static void reboot_to_setup(const char *why)
{
    ESP_LOGW(TAG, "setup mode: %s", why);
    s_setup_request = SETUP_MAGIC;
    esp_restart();
}

// BOOT held for 3 s at any time: back to setup mode (new hotspot, or a new code).
static void button_task(void *arg)
{
    (void) arg;
    int held_ms = 0;
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(100));
        held_ms = boot_held() ? held_ms + 100 : 0;
        if (held_ms >= 3000) {
            reboot_to_setup("BOOT button held");
        }
    }
}

void app_main(void)
{
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }
    char id[8];
    board_id_short(id);
    ESP_LOGI(TAG, "PhoneDesk Clicker %s, board %s", PD_FW_VERSION, id);

    gpio_config_t io = { .pin_bit_mask = 1ULL << BOOT_BUTTON, .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE };
    gpio_config(&io);

    config_load();
    mouse_start();          // the iPhone sees the mouse from power-on, whatever the network does
    wifi_init_all();

    bool want_setup = s_setup_request == SETUP_MAGIC;
    s_setup_request = 0;
    if (want_setup || !g_cfg.ssid[0] || (!g_cfg.token[0] && !g_cfg.code[0])) {
        portal_run();       // never returns
    }
    xTaskCreate(button_task, "button", 2048, NULL, 3, NULL);

    while (!wifi_connect_sta(g_cfg.ssid, g_cfg.pass, 30000)) {
        ESP_LOGW(TAG, "hotspot \"%s\" not reachable yet (is Personal Hotspot on, with Maximize Compatibility?)", g_cfg.ssid);
    }

    while (!g_cfg.token[0]) {
        pair_result_t r = link_pair();
        if (r == PAIR_REJECTED) {
            g_cfg.code[0] = 0;
            config_set_note("That code did not work (wrong, used or older than 15 min). Make a new one on PhoneDesk.");
            reboot_to_setup("code refused");
        }
        if (r == PAIR_NETWORK) {
            vTaskDelay(pdMS_TO_TICKS(5000));
        }
    }

    link_run();             // returns only when PhoneDesk revoked this board
    g_cfg.token[0] = 0;
    config_set_note("This board was unpaired on PhoneDesk. Make a new code there to pair it again.");
    reboot_to_setup("token revoked");
}
