// What the board remembers (NVS): the Wi-Fi it joins, the one-time pairing code until used, its token after.
#pragma once
#include <stdbool.h>

typedef struct {
    char ssid[33];
    char pass[65];
    char code[16];     // one-time code from the website; erased once traded for the token
    char token[96];    // secret for /ws/clicker; never leaves the board except to the server
    char host[64];     // PhoneDesk server
    char note[96];     // a message for the setup page (e.g. "the code was wrong")
} pd_config_t;

extern pd_config_t g_cfg;

void config_load(void);
void config_save(void);
void config_set_note(const char *msg);
