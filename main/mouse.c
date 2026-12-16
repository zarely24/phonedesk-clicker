// SPDX-License-Identifier: Apache-2.0
// USB start-up follows Espressif's esp-iot-solution examples/usb/device/usb_hid_device (usb_hid_device_main.c and
// tinyusb_hid.c, Apache-2.0): internal PHY in device mode, tusb_init(), a task running tud_task(), and one task that
// sends HID reports in order, waiting for each to complete.
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_private/usb_phy.h"
#include "tusb.h"
#include "mouse.h"

static const char *TAG = "mouse";

// A button must never stay down on a phone nobody is driving: while held, the website sends a keep-alive every
// 400 ms (and moves). Nothing for this long while held => release on our own.
#define HOLD_TIMEOUT_US (1500 * 1000)

typedef struct __attribute__((packed)) {
    uint8_t buttons;
    uint16_t x;
    uint16_t y;
    int8_t wheel;
} abs_report_t;

static QueueHandle_t s_q;
static TaskHandle_t s_sender;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static abs_report_t s_state = { .x = MOUSE_ABS_MAX / 2, .y = MOUSE_ABS_MAX / 2 };
static int64_t s_last_hold_us;

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static void tusb_device_task(void *arg)
{
    (void) arg;
    while (1) {
        tud_task();
    }
}

void tud_mount_cb(void)   { ESP_LOGI(TAG, "USB mounted (iPhone sees the mouse)"); }
void tud_umount_cb(void)  { ESP_LOGI(TAG, "USB unmounted"); }
void tud_suspend_cb(bool remote_wakeup_en) { (void) remote_wakeup_en; ESP_LOGI(TAG, "USB suspended"); }
void tud_resume_cb(void)  { ESP_LOGI(TAG, "USB resumed"); }

void tud_hid_report_complete_cb(uint8_t itf, uint8_t const *report, uint16_t len)
{
    (void) itf; (void) report; (void) len;
    if (s_sender) {
        xTaskNotifyGive(s_sender);
    }
}

uint16_t tud_hid_get_report_cb(uint8_t itf, uint8_t report_id, hid_report_type_t report_type, uint8_t *buffer, uint16_t reqlen)
{
    (void) itf; (void) report_id; (void) report_type; (void) buffer; (void) reqlen;
    return 0;
}

void tud_hid_set_report_cb(uint8_t itf, uint8_t report_id, hid_report_type_t report_type, uint8_t const *buffer, uint16_t bufsize)
{
    (void) itf; (void) report_id; (void) report_type; (void) buffer; (void) bufsize;
}

static void sender_task(void *arg)
{
    (void) arg;
    abs_report_t r;
    while (1) {
        if (!xQueueReceive(s_q, &r, portMAX_DELAY)) {
            continue;
        }
        if (!tud_mounted()) {
            continue;                       // not plugged in: nothing to tell
        }
        if (tud_suspended()) {
            tud_remote_wakeup();            // the iPhone's screen is off: wake it
            continue;
        }
        for (int i = 0; i < 20 && !tud_hid_ready(); i++) {
            vTaskDelay(1);
        }
        ulTaskNotifyTake(pdTRUE, 0);
        if (tud_hid_report(0, &r, sizeof(r))) {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(50));   // wait until the iPhone took it: keeps order
        }
    }
}

// Button changes are never dropped (wait for room); moves may be dropped under pressure (the next one replaces them).
static void push(bool must)
{
    abs_report_t r;
    portENTER_CRITICAL(&s_lock);
    r = s_state;
    s_state.wheel = 0;
    portEXIT_CRITICAL(&s_lock);
    if (!xQueueSend(s_q, &r, must ? pdMS_TO_TICKS(200) : 0) && must) {
        ESP_LOGW(TAG, "report queue full");
    }
}

static void watchdog_task(void *arg)
{
    (void) arg;
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(100));
        if (mouse_held() && esp_timer_get_time() - s_last_hold_us > HOLD_TIMEOUT_US) {
            mouse_release("no keep-alive from the website");
        }
    }
}

static void usb_phy_init(void)
{
    usb_phy_handle_t phy_hdl;
    usb_phy_config_t phy_conf = {
        .controller = USB_PHY_CTRL_OTG,
        .otg_mode = USB_OTG_MODE_DEVICE,
        .target = USB_PHY_TARGET_INT,
        .otg_speed = USB_PHY_SPEED_FULL,
    };
    usb_new_phy(&phy_conf, &phy_hdl);
}

void mouse_start(void)
{
    s_q = xQueueCreate(32, sizeof(abs_report_t));
    usb_phy_init();
    if (!tusb_init()) {
        ESP_LOGE(TAG, "TinyUSB init failed");
        return;
    }
    xTaskCreate(tusb_device_task, "tusb", 4096, NULL, 5, NULL);
    xTaskCreate(sender_task, "hid_send", 3072, NULL, 5, &s_sender);
    xTaskCreate(watchdog_task, "hid_wd", 2048, NULL, 4, NULL);
}

bool mouse_usb_ready(void) { return tud_mounted(); }

bool mouse_held(void)
{
    bool h;
    portENTER_CRITICAL(&s_lock);
    h = s_state.buttons & 1;
    portEXIT_CRITICAL(&s_lock);
    return h;
}

static void set_pos(int x, int y)
{
    portENTER_CRITICAL(&s_lock);
    s_state.x = (uint16_t) clampi(x, 0, MOUSE_ABS_MAX);
    s_state.y = (uint16_t) clampi(y, 0, MOUSE_ABS_MAX);
    portEXIT_CRITICAL(&s_lock);
}

void mouse_move(int x, int y)
{
    set_pos(x, y);
    s_last_hold_us = esp_timer_get_time();
    push(false);
}

void mouse_down(int x, int y)
{
    // First move there with the button up, then press: iOS sees a tap AT the point, not a drag into it.
    set_pos(x, y);
    push(true);
    portENTER_CRITICAL(&s_lock);
    s_state.buttons |= 1;
    portEXIT_CRITICAL(&s_lock);
    s_last_hold_us = esp_timer_get_time();
    push(true);
}

void mouse_up(bool has_pos, int x, int y)
{
    if (has_pos) {
        set_pos(x, y);
    }
    portENTER_CRITICAL(&s_lock);
    s_state.buttons &= (uint8_t) ~1u;
    portEXIT_CRITICAL(&s_lock);
    push(true);
}

void mouse_wheel(int v)
{
    portENTER_CRITICAL(&s_lock);
    s_state.wheel = (int8_t) clampi(v, -127, 127);
    portEXIT_CRITICAL(&s_lock);
    push(true);
}

void mouse_button(int n)
{
    if (n < 2 || n > 8) {
        return;                              // button 1 is the tap: down/up drive it
    }
    uint8_t bit = (uint8_t) (1u << (n - 1));
    portENTER_CRITICAL(&s_lock);
    s_state.buttons |= bit;
    portEXIT_CRITICAL(&s_lock);
    push(true);
    vTaskDelay(pdMS_TO_TICKS(60));           // long enough for iOS to see a click, short enough not to be a hold
    portENTER_CRITICAL(&s_lock);
    s_state.buttons &= (uint8_t) ~bit;
    portEXIT_CRITICAL(&s_lock);
    push(true);
}

void mouse_swipe(int x1, int y1, int x2, int y2, int ms)
{
    ms = clampi(ms, 50, 1000);               // under the 1.5 s hold watchdog
    int steps = ms / 16;
    mouse_down(x1, y1);
    for (int i = 1; i <= steps; i++) {
        vTaskDelay(pdMS_TO_TICKS(16));
        mouse_move(x1 + (x2 - x1) * i / steps, y1 + (y2 - y1) * i / steps);
    }
    mouse_up(true, x2, y2);
}

void mouse_keepalive(void) { s_last_hold_us = esp_timer_get_time(); }

void mouse_release(const char *why)
{
    if (!mouse_held()) {
        return;
    }
    ESP_LOGW(TAG, "releasing the button: %s", why);
    mouse_up(false, 0, 0);
}
