**English** · [简体中文](PROTOCOL.zh-CN.md)

# CN12 protocol

The CN12 port on a Panasonic ERV is where the OEM module (Wi-Fi or RS485) plugs in. It carries an
undocumented serial protocol between the module and the main board. Everything below was recovered
with a logic analyzer tapping the bus and verified by driving a real **FY-25ZDP1C** end to end. The
official Modbus register map (a useful cross-reference, from the RS485 module manual) is in
[Appendix A](#appendix-a-official-register-map).

## 1. Physical layer

- **9600 baud, 8N1**, no parity.
- Two unidirectional data lines, so the link is effectively full-duplex:

| Line | Direction | Idle voltage | Logic level |
|------|-----------|--------------|-------------|
| **A** | main board TX → module RX | ≈ 3.4 V | board is **3.3 V** |
| **B** | module TX → main board RX | ≈ 4.8 V | OEM module is **5 V** |

The 4.8 V on line B is the OEM module driving it. Once that module is gone, line B is just the
board's RX input, and the board reads a 3.3 V high fine. An ESP32 therefore connects directly, with
no level shifter. Wiring: [WIRING.md](WIRING.md).

## 2. Frame format

```
A5 A5 5A 5A | b5 b6 | op obj | payload...
└ preamble ┘ └ seq ┘ └ type ┘
```

- **Preamble** `A5 A5 5A 5A`, fixed, marks the start of every frame.
- **b5 b6** is a 16-bit little-endian sequence/checksum field (see §5).
- **op obj** is the message type (table below).
- **payload** length depends on the type. Command and status frames are **66 bytes** total.

### Message types

| op obj | Direction | Meaning | Payload (example) |
|--------|-----------|---------|-------------------|
| `03 0B` | board → module | **status report** | `36 00 00 00 [RUN][MODE][FAN] ...` |
| `02 0B` | module → board | **command (set)** | `36 00 00 00 [RUN][MODE][FAN] ...`, `FF` = leave unchanged |
| `01 0B` | module → board | poll / keepalive | `00 00 00 00` |
| `04 0B` | module → board | registration (announce) | `00 00 00 00` |
| `05 0B` | board → module | registration (ack) | `02 00 00 00 02 02` |
| `EC 03` | module → board | periodic module frame | `02 00 00 00 03 03` |
| `EE 03` | module → board | network time | see §4 |
| `ED 03` | board → module | hello / "find module" | `9D C1 ED 03 00 00 00 00` |

## 3. State and command fields

Both the status report and the command share the payload head `36 00 00 00 [RUN][MODE][FAN]`:

| Field | Payload offset | Values |
|-------|----------------|--------|
| **RUN**  | `[4]` | `00` off / `01` on |
| **MODE** | `[5]` | `00` heat-exchange / `02` recirculate / `05` exhaust (外循环, see note) |
| **FAN**  | `[6]` | `01` low / `02` medium / `03` high |

> **Mode `0x05` is model-class dependent.** On thin-domestic units (○, like the FY-25ZDP1C tested
> here) `0x05` is 外循环 (exhaust). On cold-region units (△) the same value is 严寒模式 (severe-cold);
> on commercial units (□) the modes are heat-exchange and bypass (`0x01`) instead. The official
> register map (Appendix A) lists both `0x05` meanings against their model symbols. This project
> targets the thin-domestic class, so `0x05` = exhaust is correct here.

Commands are **masked writes**: set a field to `FF` to leave it untouched.

```
power on        36 00 00 00 01 FF FF ...
power off       36 00 00 00 00 FF FF ...
fan = medium    36 00 00 00 FF FF 02 ...
mode = exhaust  36 00 00 00 FF 05 FF ...
```

On power-up the board returns to standby (`RUN=0`, default `MODE=0`, `FAN=3`); it does not remember
the previous on/off state.

## 4. Network time frame (`EE 03`, module → board, ~30 s)

8-byte payload: `[year LE16][sec][min][hour][weekday][day][month]`.
Example `EA 07 19 3B 13 07 1C 06` = 2026 / 25s / 59m / 19h / Sunday / 28 / June = **2026-06-28
19:59:25**. The OEM module fetches this from Panasonic's cloud. A replacement should source it from
NTP or the local Home Assistant clock instead and push it every ~30 s. This only affects the clock
display and on-device timers, not control. (This matches Modbus registers `0x0014`–`0x0017`.)

## 5. The `b5 b6` checksum

Command frames (`02 0B`) are **66 bytes**, and `b5 b6` is a content checksum:

```
(b5, b6) little-endian = (Σ payload + 0xC0BA) & 0xFFFF
```

where the sum runs over the full 58-byte payload (from offset `0x36` to the end of the frame). The
base `0xC0BA` was recovered by back-solving three captured OEM commands; all three agree, and a
synthesized power-on command checksummed this way is accepted by the board (RUN flips 0→1, the unit
physically starts). It is deterministic and content-derived, not a per-session handshake.

The full 66-byte command frame, with an all-`FF` (no-op) payload:

```
A5 A5 5A 5A [ck_lo ck_hi] 02 0B
36 00 00 00 FF FF FF                 <- 36 00 00 00 RUN MODE FAN
FF FF FF FF FF FF FF FF FF FF FF FF FF
7F 7F 7F
FF FF FF FF FF FF FF FF
7F 7F 7F
FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF
00 00 00 00 07 00 00 16 00           <- tail
```

RUN/MODE/FAN sit at payload `[4..6]` (frame bytes 13..15).

Two related fields that look like checksums but are not:

- The **module's** keepalive/registration frames carry **fixed** `b5 b6` constants (poll `B9 C0`,
  periodic `A4 C1`, registration `BC C0` / `9E..A4 C1`). A replacement just replays them verbatim.
- The **board's** status frames carry a `b5 b6` that is **random per power-up** (`16 E2`, `14 E2`,
  `F7 E1`, ...). It is the board's own session sequence; a replacement reads the status and ignores
  this field entirely.

## 6. Boot handshake

A replacement reproduces the module's side of the power-up exchange (identical across power cycles):

```
→ module   A5 A5 5A 5A BC C0 04 0B 00 00 00 00          announce
← board    A5 A5 5A 5A ?? ?? 05 0B 02 00 00 00 02 02     ack
→ module   A5 A5 5A 5A 9E C1 EC 03 02 00 00 00 00 00     counter 0
→ module   A5 A5 5A 5A 9F C1 EC 03 02 00 00 00 01 00     counter 1
→ module   A5 A5 5A 5A A0 C1 EC 03 02 00 00 00 02 00     counter 2
→ module   A5 A5 5A 5A A4 C1 EC 03 02 00 00 00 03 03     counter 3
→ module   A5 A5 5A 5A ?? EA 02 0B 36 00 00 00 FF FF FF  init no-op command
```

Then it enters the steady state below. Without a registered module the panel shows `F02`.

## 7. Steady-state cadence

| Frame | Period |
|-------|--------|
| poll `B9 C0 01 0B 00 00 00 00` | ~2 s |
| `A4 C1 EC 03 ...` | ~6 s |
| network time `EE 03 ...` | ~30 s |

The board answers each poll with a status frame (~2 s), which is how a replacement learns the
current state. The board also emits a hello `9D C1 ED 03` roughly every 30 s; this happens 8–10
times a minute even while a module is registered and is **not** a disconnect signal.

## 8. Notes

- **No encryption.** The whole protocol is plaintext.
- **Schedules live in the cloud / app**, not on the board (they are lost on power cut). A
  replacement can ignore them and let Home Assistant automations send the on/off commands instead.
- The thin domestic units expose only RUN/MODE/FAN. Larger models add temperature, humidity, filter
  life, and severe-cold registers (Appendix A); this component does not implement them yet.

## Appendix A: official register map

This is the Modbus register map from the **FY-RS15ZDP2C** RS485-module manual. That module is a
sibling of the Wi-Fi module on the same CN12 bus; it exposes these registers over RS485 to the
outside world. This project speaks the raw CN12 protocol directly rather than Modbus, but the map is
a useful reference for what the hardware can do, and the values cross-check (heat-exchange `0x00`,
recirculate `0x02`, fan `1/2/3` all match the CN12 captures).

Modbus-RTU basics: 9600 8N1, 16-bit CRC, **big-endian** data, slave address 1–63, function codes
`0x03` read / `0x06` write-single / `0x10` write-multiple.

**Control registers (read/write — the ones you set):**

| Addr | Function | R/W | Values |
|------|----------|-----|--------|
| `0x0001` | Power | R/W | `0x0000` off, `0x0001` on |
| `0x0002` | Mode | R/W | `0x0000` heat-exchange (△○□), `0x0001` bypass (□), `0x0002` recirculate (△○), `0x0005` exhaust 外循环 (○) **or** severe-cold 严寒模式 (△) |
| `0x0003` | Fan | R/W | `0x0001` low, `0x0002` medium, `0x0003` high |
| `0x000E` | OA filter replacement period | R/W | `0x01` 60d, `0x02` 90d, `0x03` 120d, `0x04` 150d, `0x05` 180d |
| `0x0011` | Timer-on time (hour, min) | R/W | hour 0–23, min 0–59, `0x7F` = unset |
| `0x0012` | Timer-on enable / cancel | R/W | `0x00` off, `0x01` on |
| `0x0013` | Timer-off time (hour, min) | R/W | hour 0–23, min 0–59, `0x7F` = unset |
| `0x0014`–`0x0017` | Network time (year, sec, min/hour, weekday/day/month) | W | `0xFF`/`0xFFFF` = skip |

**Monitor registers (read-only — status and sensors):**

| Addr | Function | Values |
|------|----------|--------|
| `0x0004` | Mode status | `0x0000` heat-exchange, `0x0002` recirculate, `0x0005` severe-cold |
| `0x0005` | Fan status | `0x0000` stopped, `0x0001` low, `0x0002` medium, `0x0003` high |
| `0x0007` | Return-air humidity | `0x00`–`0x64` = 0–100 %, `0xFF` invalid |
| `0x0008` | Outdoor-air temp / Return-air temp | −30…+50 °C (`0xE2`=−30 … `0x32`=50), `0xFF` invalid |
| `0x0009` | Cold-region control status | `0x00` none, `0x01` anti-condensation, `0x02` anti-freeze |
| `0x000B` | OA filter clean countdown | 0–720 h |
| `0x000D` | OA filter replacement countdown | 0–2880 h |
| `0x000F` | Fault status | motor / board / inter-unit / sensor / damper fault codes |

Applicability differs by model class (the manual marks each value: △ cold-region thin, ○ thin
domestic, □ commercial). A thin domestic unit like the FY-25ZDP1C exposes the power/mode/fan core;
the sensor and fault registers belong mostly to the larger units.
