#pragma once
#include <stdbool.h>

void wifi_init_all(void);                         // netif, event loop, driver
bool wifi_connect_sta(const char *ssid, const char *pass, int timeout_ms);   // and keep reconnecting
bool wifi_sta_up(void);
int  wifi_rssi(void);
void wifi_start_setup_ap(char *name_out, int n);  // open AP "PhoneDesk-Clicker-XXXX" at 192.168.4.1
int  wifi_scan_names(char names[][33], int max);  // nearby networks for the setup page
