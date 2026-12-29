#!/usr/bin/env python3
"""Decode and build Panasonic ERV CN12 frames. See ../docs/PROTOCOL.md.

Pure Python 3, no dependencies. Handy when adapting the component to another
model: capture frames off the bus, decode them here, and build test commands.

Usage:
  decode.py A5 A5 5A 5A 16 E2 03 0B 36 00 00 00 01 00 03 ...   # decode a captured frame
  decode.py build 1 - 2     # build a command frame: RUN=1, MODE=unchanged, FAN=2
                            #   each field is a number (0x05 or 5) or '-' to leave it unchanged

Examples:
  decode.py build 1 - -     # power on
  decode.py build 0 - -     # power off
  decode.py build - 5 -     # mode = exhaust (0x05 on thin-domestic units)
"""
import sys

FRAME_BASE = 0xC0AD
CKSUM_BASE = FRAME_BASE + 0x02 + 0x0B  # command base (0xC0BA)

# 58-byte command payload template; 0xFF means "leave this field unchanged".
# RUN/MODE/FAN live at offsets [4]/[5]/[6].
PAYLOAD = bytes([
    0x36, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF,
    *([0xFF] * 13), 0x7F, 0x7F, 0x7F, *([0xFF] * 8), 0x7F, 0x7F, 0x7F, *([0xFF] * 15),
    0x00, 0x00, 0x00, 0x00, 0x07, 0x00, 0x00, 0x16, 0x00,
])

MODE = {0: "heat-exchange", 1: "bypass", 2: "recirculate", 5: "exhaust / severe-cold"}
OPOBJ = {
    (0x03, 0x0B): "status", (0x02, 0x0B): "command", (0x01, 0x0B): "poll",
    (0x04, 0x0B): "register", (0x05, 0x0B): "register-ack", (0xEC, 0x03): "keepalive",
    (0xEE, 0x03): "net-time", (0xED, 0x03): "hello",
}

# FY-25ZDP1C captures only. The four length bytes are part of the payload
# but not included in the data length. No complete ack or net-time reference yet.
DATA_LENGTHS = {
    (0x03, 0x0B): 54, (0x02, 0x0B): 54, (0x01, 0x0B): 0,
    (0x04, 0x0B): 0, (0xEC, 0x03): 2, (0xED, 0x03): 0,
}


def cksum(payload, base=CKSUM_BASE):
    """Sum the full payload, including its length prefix. Default to a command."""
    return (sum(payload) + base) & 0xFFFF


def build(run, mode, fan):
    p = bytearray(PAYLOAD)
    for offset, value in ((4, run), (5, mode), (6, fan)):
        if value is not None:
            p[offset] = value
    ck = cksum(p)
    header = bytes([0xA5, 0xA5, 0x5A, 0x5A, ck & 0xFF, ck >> 8, 0x02, 0x0B])
    return header + bytes(p)


def decode(b):
    if len(b) < 8 or b[:4] != b"\xa5\xa5\x5a\x5a":
        return "not a CN12 frame (missing A5 A5 5A 5A preamble)"
    b5, b6, op, obj = b[4], b[5], b[6], b[7]
    kind = OPOBJ.get((op, obj), "?")
    lines = [f"{kind}: op={op:02X} obj={obj:02X}  b5b6={b5:02X} {b6:02X}  ({len(b)} bytes)"]
    if (op, obj) in ((0x03, 0x0B), (0x02, 0x0B)) and len(b) >= 15 and b[8] == 0x36:
        run, mode, fan = b[12], b[13], b[14]
        run_s = {0: "off", 1: "on"}.get(run, "?")
        lines.append(f"  RUN={run} ({run_s})  MODE={mode} ({MODE.get(mode, '?')})  FAN={fan}")
    size = DATA_LENGTHS.get((op, obj))
    if size is not None:
        if len(b) != 12 + size or b[8:12] != size.to_bytes(4, "little"):
            lines.append(f"  checksum not checked: expected {12 + size} bytes and data length {size}")
        else:
            base = FRAME_BASE + op + obj
            ck = cksum(b[8:], base)
            ok = ck == int.from_bytes(b[4:6], "little")
            lines.append(f"  checksum (Σpayload+0x{base:04X}) = {ck & 0xFF:02X} {ck >> 8:02X}"
                         f"  ->  {'OK' if ok else 'MISMATCH'}")
    return "\n".join(lines)


def field(s):
    return None if s in ("-", "x", "ff", "FF") else int(s, 0)


def main(argv):
    if not argv:
        print(__doc__)
        return
    if argv[0] == "build":
        args = (argv + ["-", "-", "-"])[1:4]
        print(" ".join(f"{x:02X}" for x in build(field(args[0]), field(args[1]), field(args[2]))))
    else:
        digits = "".join(c for c in "".join(argv) if c in "0123456789abcdefABCDEF")
        print(decode(bytes.fromhex(digits)))


if __name__ == "__main__":
    main(sys.argv[1:])
