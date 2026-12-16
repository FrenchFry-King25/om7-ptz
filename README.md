# OM7 PTZ

A Windows app that points an iPhone on a DJI Osmo Mobile 7 from across a room, or across an ocean.

**This project is unofficial. It is not affiliated with, endorsed by, or supported by DJI.** Do not use DJI or Osmo logos with this tool.

## Why this exists

Future [Mars](https://mars.cs.virginia.edu/) meetings need a camera that someone in the room can leave on a gimbal, while someone else aims it. Jingyi Li is often in Spain. This stack lets a person on a Windows PC pan and tilt that iPhone so Jingyi (or anyone else on the call) can look around the table without asking someone to walk over and nudge the phone.

The PC never talks to DJI’s app. An ESP32 sits on USB, pretends to be a BLE remote, and moves the Osmo Mobile 7. Zoom still lives on the iPhone (the gimbal motors only pan, tilt, and roll).

Typical setup: iPhone  in the clamp, OM 7 on a table, ESP32 plugged into the Windows machine that is already in the Zoom or Teams call. Point the stick. The meeting sees what the phone sees.

## Hardware

- Windows 10 or 11 (x64)
- ESP32-S3 board with a **CP210x** USB-UART (firmware default). An ESP32-WROOM-32 also builds (`esp32dev`) but is not what the installer flashes.
- USB data cable (not charge-only)
- DJI Osmo Mobile 7, powered on, **not** connected to DJI Mimo or the iPhone over Bluetooth

## Install (Windows)

From the [latest Release](https://github.com/FrenchFry-King25/om7-ptz/releases):

- **Installer:** `OM7-PTZ-<version>-win-x64-setup.exe` (desktop and Start menu shortcut)
- **Portable:** `OM7-PTZ-<version>-win-x64-portable.exe` (no install)

The first launch is unsigned, so Windows SmartScreen may appear. Choose **More info**, then **Run anyway**. Some antivirus tools flag `esptool.exe` (used only for Re-flash). That is a known false positive on Espressif's own builds; allow it or skip re-flash.

### First run

1. Plug in the ESP32.
2. Power the OM 7. Close DJI Mimo. Turn off Bluetooth on the iPhone, or disconnect the gimbal in iOS Bluetooth settings. The gimbal accepts only one BLE client.
3. Open OM7 PTZ. The window lists the same steps. It should open the CP210x port, scan, and connect with no extra clicks.
4. When the header says **Gimbal: ready**, drag the pan/tilt pad or use WASD.

If you previously used a browser tab on the COM port, close it first.

## How auto-connect works

In the desktop app:

- USB serial is claimed automatically (Silicon Labs vendor ID `10C4`).
- After the port opens, the ESP32 scans for names containing `OM` or `Osmo` and connects to the strongest match.
- If the gimbal drops (phone grabbed it, power cycle), the app scans again every few seconds until it comes back.
- **Disconnect** stops that retry so you can let a phone take over. **Connect best match** turns retry back on.
- Unplug and replug USB: the app reopens the port.

## Re-flash ESP

Use this only if the board will not boot or you want to restore the bundled firmware.

1. Leave USB plugged in.
2. Click **Re-flash ESP** and confirm.
3. The app closes the serial port, runs bundled esptool v5.4.0, then reconnects.

Flashing is at your own risk. A failed flash is usually recoverable by running Re-flash again (or `esptool` from a PC). Do not unplug power in the middle of a write.

## Build from source

Need: Python 3.11+, Node 22, PlatformIO (`pip install platformio`).

```
powershell -File tools/build_app_firmware.ps1
powershell -File tools/fetch_esptool.ps1
cd app
npm ci
npm start
```

Package locally:

```
cd app
npx electron-builder --win nsis portable --x64 --publish never
```

Flash firmware only:

```
python -m platformio run -d firmware -e esp32s3 -t upload
```

PlatformIO picks the serial port. Pass `--upload-port COMx` if more than one adapter is present.

Browser-only UI (no auto serial pick):

```
python -m http.server 8000 --directory web --bind 127.0.0.1
```

Open http://localhost:8000 in Chrome or Edge.

## Troubleshooting

| Symptom | What to try |
| --- | --- |
| Serial stays closed | Unplug USB, close other serial apps, plug in again. Install the [CP210x driver](https://www.silabs.com/developers/usb-to-uart-bridge-vcp-drivers). |
| Gimbal never ready | Phone still holds BLE. Forget the device in iOS Bluetooth. |
| COM port busy | Only one program can open the port. Close Edge, a serial monitor, or a second OM7 PTZ window. |
| SmartScreen | More info, Run anyway. |
| Antivirus on esptool | Allow the file. Source: https://github.com/espressif/esptool/releases/tag/v5.4.0 |
| Motion feels reversed | Invert pan / invert tilt checkboxes. |

## License

MIT, Copyright (c) 2026 Amith Polineni. See LICENSE. Bundled esptool is GPLv2; see THIRD_PARTY_NOTICES.md.
