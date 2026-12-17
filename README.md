# PhoneDesk Clicker

An **ESP32-S3** board that clicks on an iPhone for PhoneDesk. It plugs into the iPhone as a wired USB mouse
(the iPhone follows it with **AssistiveTouch**), gets internet from the **iPhone's own Personal Hotspot**, and clicks
exactly where you click on the iPhone's page on the PhoneDesk website.

```
PhoneDesk website ──► PhoneDesk server ──► ESP32 (on the iPhone's hotspot) ──USB cable──► iPhone
```

Each board has its own **board ID** (from its chip, e.g. `PD-3F7A`). You see it in its setup Wi-Fi name, on its
setup page, and on the iPhone's PhoneDesk page once paired, so you always know which board drives which iPhone.

## What you need

- An **ESP32-S3** dev board with two USB-C ports (e.g. ESP32-S3-DevKitC-1): **UART** (flashing, power) and **USB**
  (to the iPhone). Plain ESP32 / C3 boards cannot be a USB mouse.
- iPhone with **USB-C** (15 and newer): a USB-C to USB-C cable.
  iPhone with **Lightning** (14 and older, e.g. iPhone 12): Apple's **Lightning to USB 3 Camera Adapter** with a
  charger plugged into its Lightning port.
- A USB charger for the board's UART port, so the iPhone does not have to power the board.

## 1. Flash it (once per board, on any computer with Chrome or Edge)

1. Download `phonedesk-clicker-full.bin` from this repo's **Releases** (or the latest **Actions** build).
2. Plug the board's **UART** port into the computer.
3. Open <https://espressif.github.io/esptool-js/> in Chrome or Edge, **Connect**, pick the board's port
   (CP210x / USB-to-UART / COMx). If it fails: hold **BOOT**, press **RST**, release **BOOT**, try again.
4. Flash address **`0x0`**, file `phonedesk-clicker-full.bin`, **Program**. When done, press **RST**.

With ESP-IDF instead: `idf.py set-target esp32s3 && idf.py -p PORT flash monitor`.

## 2. Set up the iPhone (once)

- **Settings › Accessibility › Touch › AssistiveTouch: On.** This is what lets the iPhone follow a mouse.
  - In AssistiveTouch, set **Idle Opacity** low and drag the floating button to a corner where it is out of the way.
  - **Settings › Accessibility › Pointer Control**: **Automatically Hide Pointer: Off** (you see where it is);
    **Pointer Animations: Off** (clicks land faster).
- **Settings › Personal Hotspot**: **Allow Others to Join: On**, **Maximize Compatibility: On** (the board only
  uses 2.4 GHz Wi-Fi). Note the hotspot name (the iPhone's name) and the password.

## 3. Pair the board with the iPhone (from the PhoneDesk Viewer app)

1. Power the board near the iPhone. A new board starts in **setup mode** by itself (to set up a board again later,
   hold **BOOT** for 3 seconds).
2. In **PhoneDesk Viewer**, tap **Connect ESP32 clicker** → **Find the board**. It shows up as its board ID
   (`PD-3F7A`).
3. Pick the Wi-Fi: the app lists the networks **the board** can see (2.4 GHz only). For this iPhone's own hotspot,
   turn on Maximize Compatibility first. Enter the password → **Connect and pair**.
4. The app gets a pairing code from PhoneDesk for this iPhone, hands it to the board with the Wi-Fi, and shows each
   step: joining Wi-Fi, then paired with PhoneDesk. A wrong password or a network the board cannot see is reported
   right there.
5. Plug the board's **USB** port into the iPhone. The iPhone's page on PhoneDesk shows **Control: ready** and the
   board ID.

Click on the iPhone's video on PhoneDesk: the iPhone taps there. Hold and drag to scroll or swipe; the mouse
wheel scrolls.

### The side rail: buttons, keyboard, sharing (firmware 0.3.0+)

The board is a mouse **and** a keyboard. The iPhone's side rail on PhoneDesk uses both: Home, Recent apps, Back,
Close app, Search, Control Center, Notifications, arrows (swipes), Keyboard, Paste, Copy, Undo, Select all.
Five of them are extra mouse buttons; tell the iPhone once what they do:

1. Plug the board into the iPhone. **Settings › Accessibility › Touch › AssistiveTouch › Devices** → tap the
   board (**PhoneDesk Clicker**) → **Customize Additional Buttons…**
2. Press each button on PhoneDesk; the iPhone asks what it does:

   | Press on PhoneDesk | Pick on the iPhone | Mouse button |
   |---|---|---|
   | Home | Home | 3 |
   | Recent apps | App Switcher | 4 |
   | Notifications (bell) | Notification Center | 5 |
   | Control Center (sliders) | Control Center | 6 |
   | Search | Spotlight | 7 |

Back swipes in from the left edge; the arrows swipe; Close app opens the App Switcher and swipes the app away.
Typing uses a US keyboard layout (no emoji or accented letters).

**Start sharing from PhoneDesk:** when iOS has ended the screen share, **Start sharing (via ESP32)** on the iPhone's
page goes Home, opens Spotlight, types "PhoneDesk Viewer", opens it and confirms the share sheet.

**Fallback without the app:** in setup mode, press **BOOT** briefly: the board opens a Wi-Fi called
`PhoneDesk-Clicker-XXXX` with a setup page at `http://192.168.4.1`, where you enter the Wi-Fi and a code from
**Pair ESP32** on the iPhone's PhoneDesk page.

**Unpair** on the website stops the board at once; it then comes back in setup mode by itself.

## Updating the board

From **0.3.0** on, the board updates itself: when a newer release is out, an admin sees **Update ESP32 to vX.Y.Z**
on the iPhone's PhoneDesk page. The board downloads it from this repo's Releases (it refuses any other link),
restarts in about a minute, and keeps its Wi-Fi and pairing. If the new version cannot reach PhoneDesk, the board
goes back to the previous one by itself.

**Going from 0.2.x to 0.3.0** needs one last flash by cable (step 1): the board's memory gets the second slot that
updates need. That erases its settings, so set it up again from the app afterwards (step 3).

## How it stays safe

- The board only reaches out (to PhoneDesk); nothing on the internet can connect to it.
- Its token works for one iPhone only, is stored on the board, and is never typed or shown. Pairing a new board,
  or **Unpair ESP32** on the website, revokes it.
- A held button is released when the website lets go, when the link drops, or if no keep-alive arrives for
  1.5 seconds.
- Setup (Bluetooth, or the fallback Wi-Fi page) only runs in setup mode and closes after 15 minutes. The Bluetooth
  session is encrypted, so the Wi-Fi password and the code never cross the air in clear.

## Building

GitHub Actions builds every push (ESP-IDF v5.4); a `v*` tag publishes a release with the `.bin` files.

## Credits

Built from Espressif's [esp-iot-solution](https://github.com/espressif/esp-iot-solution)
`examples/usb/device/usb_hid_device` (Apache-2.0); the USB descriptor code comes from TinyUSB (MIT, Ha Thach).
See `NOTICE`.
