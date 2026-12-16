"""Talk to the bridge without the web page: reset, ping, scan, print lines.

Sends no motion commands unless --nudge is given.

Run: python tools/bridge_probe.py --port COMx [--scan 5] [--connect] [--nudge 10]
"""

from __future__ import annotations

import argparse
import time

import serial


def frame(cmd: int, payload: bytes = b"") -> bytes:
    x = cmd ^ len(payload)
    for b in payload:
        x ^= b
    return bytes([0xA5, cmd, len(payload)]) + payload + bytes([x])


def pump(ser: serial.Serial, seconds: float, until: str | None = None) -> list[str]:
    lines: list[str] = []
    end = time.time() + seconds
    while time.time() < end:
        raw = ser.readline()
        if not raw:
            continue
        line = raw.decode(errors="replace").rstrip()
        if not line:
            continue
        print(line)
        lines.append(line)
        if until and until in line:
            break
    return lines


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", required=True, help="ESP32 USB serial port, for example COM5")
    ap.add_argument("--scan", type=int, default=5, help="scan seconds (0 = skip)")
    ap.add_argument("--connect", action="store_true", help="connect to the best candidate after scanning")
    ap.add_argument("--listen", type=float, default=6.0, help="seconds to listen after connecting")
    ap.add_argument("--nudge", type=float, default=0.0,
                    help="after connecting, yaw at this many deg/s for 1 s each way, then stop")
    args = ap.parse_args()

    ser = serial.Serial()
    ser.port = args.port
    ser.baudrate = 115200
    ser.timeout = 0.2
    ser.dtr = False
    ser.rts = False
    ser.open()

    # EN pulse via RTS so the boot banner is captured.
    ser.rts = True
    time.sleep(0.1)
    ser.rts = False
    pump(ser, 2.5)

    ser.write(frame(0x00))
    pump(ser, 0.5)

    if args.scan:
        ser.write(frame(0x01, bytes([args.scan])))
        pump(ser, args.scan + 3, until="SCAN DONE")

    if args.connect:
        ser.write(frame(0x02, bytes([0xFF])))
        pump(ser, 10, until="STATE ready")
        pump(ser, args.listen)
        if args.nudge:
            for direction in (1, -1):
                speed = int(args.nudge * 10 * direction)
                cmd = frame(0x10, speed.to_bytes(2, "little", signed=True) + bytes(4))
                print(f"-- nudge yaw {speed / 10:+.1f} deg/s for 1 s")
                end = time.time() + 1.0
                while time.time() < end:
                    ser.write(cmd)
                    pump(ser, 0.1)
                ser.write(frame(0x10, bytes(6)))
                print("-- stop")
                pump(ser, 1.5)
        ser.write(frame(0x03))
        pump(ser, 2)

    ser.close()


if __name__ == "__main__":
    main()
