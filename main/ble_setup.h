#pragma once
// Setup over Bluetooth, from the PhoneDesk Viewer app: Espressif's standard provisioning (encrypted session),
// advertised as the board ID ("PD-3F7A"). The app first sends the pairing code to the "pd-code" endpoint, then the
// Wi-Fi name and password; the board tries the Wi-Fi at once and tells the app "joined" or the exact reason it
// failed. Never returns: restarts once set up, or after 15 minutes, or into the web setup page if BOOT is pressed.
void ble_setup_run(void);
