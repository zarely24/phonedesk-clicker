// Firmware updates over the air: PhoneDesk sends a release link, the board installs it into its other app slot
// and restarts. A new version that never reaches PhoneDesk (or setup mode) is undone by the bootloader.
#pragma once
#include <stdbool.h>

typedef void (*ota_report_fn)(const char *state, int pct, const char *msg);

bool ota_start(const char *url, ota_report_fn report);   // false: refused (bad link, or one already running)
bool ota_running(void);
void ota_mark_good(void);                                // this version works: keep it
