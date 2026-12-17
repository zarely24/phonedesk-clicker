// SPDX-License-Identifier: Apache-2.0
// USB start-up follows Espressif's esp-iot-solution examples/usb/device/usb_hid_device (usb_hid_device_main.c and
// tinyusb_hid.c, Apache-2.0): internal PHY in device mode, tusb_init(), a task running tud_task(), and one task that
// sends HID reports in order, waiting for each to complete.
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/stream_buffer.h"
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

// One queue for both reports, so mouse and keyboard reach the iPhone in the order they were asked.
typedef struct {
    uint8_t id;
    uint8_t len;
    uint8_t data[8];
} hid_item_t;

static QueueHandle_t s_q;
static StreamBufferHandle_t s_typing;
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
    hid_item_t r;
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
        if (tud_hid_report(r.id, r.data, r.len)) {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(50));   // wait until the iPhone took it: keeps order
        }
    }
}

// Button changes are never dropped (wait for room); moves may be dropped under pressure (the next one replaces them).
static void push(bool must)
{
    hid_item_t it = { .id = REPORT_ID_MOUSE, .len = sizeof(abs_report_t) };
    portENTER_CRITICAL(&s_lock);
    memcpy(it.data, &s_state, sizeof(abs_report_t));
    s_state.wheel = 0;
    portEXIT_CRITICAL(&s_lock);
    if (!xQueueSend(s_q, &it, must ? pdMS_TO_TICKS(200) : 0) && must) {
        ESP_LOGW(TAG, "report queue full");
    }
}

static void push_key(uint8_t mod, uint8_t code)
{
    hid_item_t it = { .id = REPORT_ID_KEYBOARD, .len = 8, .data = { mod, 0, code } };
    if (!xQueueSend(s_q, &it, pdMS_TO_TICKS(200))) {
        ESP_LOGW(TAG, "report queue full (key)");
    }
}

// ---- keyboard ---------------------------------------------------------------------------------------------
#define MOD_SHIFT 0x02

// ASCII 0x20..0x7E -> HID usage on a US layout; bit 7 set = with Shift. Plus \n (Enter) and \t (Tab).
static uint8_t ascii_key(char c)
{
    static const uint8_t map[95] = {
        0x2C, 0x9E, 0xB4, 0xA0, 0xA1, 0xA2, 0xA4, 0x34, 0xA6, 0xA7, 0xA5, 0xAE, 0x36, 0x2D, 0x37, 0x38,   //  !"#$%&'()*+,-./
        0x27, 0x1E, 0x1F, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0xB3, 0x33, 0xB6, 0x2E, 0xB7, 0xB8,   // 0-9 :;<=>?
        0x9F, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8A, 0x8B, 0x8C, 0x8D, 0x8E, 0x8F, 0x90, 0x91, 0x92,   // @A-O
        0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9A, 0x9B, 0x9C, 0x9D, 0x2F, 0x31, 0x30, 0xA3, 0xAD,   // P-Z [\]^_
        0x35, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10, 0x11, 0x12,   // `a-o
        0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0xAF, 0xB1, 0xB0, 0xB5,         // p-z {|}~
    };
    if (c == '\n') {
        return 0x28;
    }
    if (c == '\t') {
        return 0x2B;
    }
    if (c < 0x20 || c > 0x7E) {
        return 0;
    }
    return map[c - 0x20];
}

void kb_tap(uint8_t mod, uint8_t code)
{
    push_key(mod, code);
    vTaskDelay(pdMS_TO_TICKS(15));
    push_key(0, 0);
}

bool kb_type(const char *text)
{
    size_t n = strlen(text);
    return n == 0 || xStreamBufferSend(s_typing, text, n, pdMS_TO_TICKS(100)) == n;
}

// Types at ~30 characters a second: fast, but slow enough that iOS never drops or reorders a key.
static void typing_task(void *arg)
{
    (void) arg;
    char c;
    while (1) {
        if (xStreamBufferReceive(s_typing, &c, 1, portMAX_DELAY) != 1) {
            continue;
        }
        uint8_t k = ascii_key(c);
        if (!k) {
            continue;
        }
        push_key((k & 0x80) ? MOD_SHIFT : 0, k & 0x7F);
        vTaskDelay(pdMS_TO_TICKS(12));
        push_key(0, 0);
        vTaskDelay(pdMS_TO_TICKS(18));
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
    s_q = xQueueCreate(48, sizeof(hid_item_t));
    s_typing = xStreamBufferCreate(2048, 1);
    usb_phy_init();
    if (!tusb_init()) {
        ESP_LOGE(TAG, "TinyUSB init failed");
        return;
    }
    xTaskCreate(tusb_device_task, "tusb", 4096, NULL, 5, NULL);
    xTaskCreate(sender_task, "hid_send", 3072, NULL, 5, &s_sender);
    xTaskCreate(watchdog_task, "hid_wd", 2048, NULL, 4, NULL);
    xTaskCreate(typing_task, "typing", 2048, NULL, 4, NULL);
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
