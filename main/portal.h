#pragma once
// Setup mode: an open Wi-Fi "PhoneDesk-Clicker-XXXX" with a page at 192.168.4.1 (opens by itself on most
// phones). It asks for the hotspot name, its password and the code from the website. Never returns: it
// restarts the board once saved (or after 15 minutes).
void portal_run(void);
