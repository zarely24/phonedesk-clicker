// PhoneDesk Clicker: the USB side. An absolute mouse (0..32767 on each axis) the iPhone follows with AssistiveTouch,
// and a keyboard that types into the focused field.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define MOUSE_ABS_MAX 32767
#define REPORT_ID_MOUSE    1
#define REPORT_ID_KEYBOARD 2

void mouse_start(void);               // USB PHY + TinyUSB + the report task
bool mouse_usb_ready(void);           // plugged into the iPhone and enumerated
bool mouse_held(void);
void mouse_move(int x, int y);
void mouse_down(int x, int y);
void mouse_up(bool has_pos, int x, int y);
void mouse_wheel(int v);
void mouse_button(int n);             // click button n (2..8): AssistiveTouch runs the job given to it
void mouse_swipe(int x1, int y1, int x2, int y2, int ms);   // press, glide, release (Back = in from the left edge)
void kb_tap(uint8_t mod, uint8_t code);   // one key (HID usage) with modifiers, e.g. Cmd+C
bool kb_type(const char *text);           // ASCII typed as a US keyboard; false if the typing queue is full
void mouse_keepalive(void);           // the website still holds the button
void mouse_release(const char *why);  // button up now (link lost, timeout, ...)
