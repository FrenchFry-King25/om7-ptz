# Third-party notices

OM7 PTZ is MIT licensed (see LICENSE). The Windows app also ships other programs and libraries.

## esptool (GPLv2)

The Re-flash ESP feature bundles `esptool.exe` from Espressif.

- Project: https://github.com/espressif/esptool
- Version used: v5.4.0
- Windows build: https://github.com/espressif/esptool/releases/download/v5.4.0/esptool-v5.4.0-windows-amd64.zip
- SHA256 of that zip: `b7f6b9dd301a210b31f4829118c909c84aae23107f9ca1fdc14ccf4d7384be2e`
- License: GNU General Public License v2.0 (or later, as stated by the project)
- Full license text: [licenses/GPL-2.0.txt](licenses/GPL-2.0.txt)

esptool is a separate GPLv2 program. OM7 PTZ launches it as an external executable. Source for that version is the v5.4.0 tag on the GitHub repo above.

## Electron

- https://www.electronjs.org/
- License: MIT
- Chromium and Node.js licenses ship inside the Electron distribution.

## electron-builder (dev / packaging)

- https://github.com/electron-userland/electron-builder
- License: MIT

## NimBLE-Arduino

- https://github.com/h2zero/NimBLE-Arduino
- Used in the ESP32 firmware
- License: Apache License 2.0

## Arduino-ESP32 / ESP-IDF

- https://github.com/espressif/arduino-esp32
- https://github.com/espressif/esp-idf
- License: Apache License 2.0 (Espressif components as published)

## GNU GPL v2

The complete GNU GPL version 2 text is in `licenses/GPL-2.0.txt`, which is copied into the Windows app resources next to this file.
