"""Check the DUML encoder used by the firmware against known-good OM packets.

Run: python tools/duml_selftest.py
"""

from __future__ import annotations

import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MAIN_CPP = ROOT / "firmware" / "src" / "main.cpp"


def crc8(data: bytes, seed: int = 0x77) -> int:
    c = seed
    for b in data:
        c ^= b
        for _ in range(8):
            c = (c >> 1) ^ 0x8C if c & 1 else c >> 1
    return c


def crc16(data: bytes, seed: int = 0x3692) -> int:
    c = seed
    for b in data:
        c ^= b
        for _ in range(8):
            c = (c >> 1) ^ 0x8408 if c & 1 else c >> 1
    return c


def encode(sender: int, receiver: int, seq: int, cmd_type: int, cmd_set: int,
           cmd_id: int, payload: bytes) -> bytes:
    """Mirror of duml::encode in firmware/src/duml.cpp."""
    total = 13 + len(payload)
    head = bytes([0x55, total & 0xFF, ((total >> 8) & 0x03) | (1 << 2)])
    head += bytes([crc8(head)])
    body = struct.pack("<BBHBBB", sender, receiver, seq, cmd_type, cmd_set, cmd_id)
    frame = head + body + payload
    return frame + struct.pack("<H", crc16(frame))


def build_rotate(seq: int, cmd_id: int, yaw: int, roll: int, pitch: int,
                 mode: int, time: int) -> bytes:
    """Mirror of om::buildRotate."""
    payload = struct.pack("<hhhBB", yaw, roll, pitch, mode, time)
    return encode(0x02, 0x04, seq, 0x00, 0x04, cmd_id, payload)


def alkersan_rotate(yaw: int, pitch: int, roll: int, time: int, mode: int) -> bytes:
    """Byte-for-byte port of Gimbal.rotate() from alkersan/om-research (OM2-OM4)."""
    header = bytes([0x55, 0x15, 0x04, 0xA9])
    body = bytearray([0x02, 0x04, 0x01, 0x00, 0x00, 0x04])
    body.append(0x0C if mode == 0x80 else 0x14)
    payload = struct.pack("<hhh", yaw, roll, pitch) + bytes([mode, time])
    crc = crc16(bytes(body) + payload, seed=0xDF0C)
    return header + bytes(body) + payload + struct.pack("<H", crc)


# Header-less OM captures from the reveng comment in alkersan/om-research gimbal.py.
# All are 21-byte frames, so the header is 55 15 04 a9.
OM_CAPTURES = [
    "02031c004003f8ef979092ef3963f55eaa",
    "02044700400414c20100002000050feb63",
    "02045e004004143efe00002000050fa2e7",
    "02047300400414c20100002000050f2f9a",
]

SELFTEST_ARGS = dict(seq=1, cmd_id=0x0C, yaw=-1500, roll=0, pitch=0, mode=0x80, time=10)


def firmware_vector() -> bytes | None:
    if not MAIN_CPP.exists():
        return None
    m = re.search(r"kSelfTestFrame\[\]\s*=\s*\{([^}]*)\}", MAIN_CPP.read_text())
    if not m:
        return None
    return bytes(int(x, 16) for x in re.findall(r"0x([0-9a-fA-F]{2})", m.group(1)))


def main() -> int:
    failures = 0

    def check(name: str, ok: bool, detail: str = "") -> None:
        nonlocal failures
        print(f"[{'PASS' if ok else 'FAIL'}] {name}{(' - ' + detail) if detail else ''}")
        failures += 0 if ok else 1

    check("crc8(55 15 04) == a9", crc8(bytes([0x55, 0x15, 0x04])) == 0xA9)
    check("crc16(55 15 04 a9) == df0c (OM rotator seed)",
          crc16(bytes([0x55, 0x15, 0x04, 0xA9])) == 0xDF0C)

    for hexstr in OM_CAPTURES:
        frame = bytes([0x55, 0x15, 0x04, 0xA9]) + bytes.fromhex(hexstr)
        want = struct.unpack("<H", frame[-2:])[0]
        check(f"capture {hexstr[:14]}... crc16", crc16(frame[:-2]) == want)

    for yaw, pitch, roll, mode, cmd in [(-1500, 0, 0, 0x80, 0x0C), (1500, 0, 0, 0x80, 0x0C),
                                        (450, -120, 30, 0x04, 0x14), (0, 0, 0, 0x05, 0x14)]:
        ours = build_rotate(1, cmd, yaw, roll, pitch, mode, 10)
        theirs = alkersan_rotate(yaw, pitch, roll, 10, mode)
        check(f"rotate yaw={yaw} pitch={pitch} roll={roll} mode={mode:#04x} matches alkersan",
              ours == theirs, ours.hex(" "))

    vec = build_rotate(**SELFTEST_ARGS)
    print("firmware self-test frame:", ", ".join(f"0x{b:02x}" for b in vec))
    fw = firmware_vector()
    if fw is None:
        check("firmware kSelfTestFrame present", False, str(MAIN_CPP))
    else:
        check("firmware kSelfTestFrame matches", fw == vec, fw.hex(" "))

    pwm = encode(0x02, 0x04, 1, 0x00, 0x04, 0x01, struct.pack("<HHH", 1024, 1024, 1024))
    print("PWM center frame (seq 1):", pwm.hex(" "))

    print("OK" if failures == 0 else f"{failures} failure(s)")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
