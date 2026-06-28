**English** · [简体中文](WIRING.zh-CN.md)

# Wiring and power

The ERV is mains powered and this replaces an OEM part, so work with the unit unplugged and know
what you are doing. The CN12 bus is low-voltage logic, but the appliance around it is not. You do
this at your own risk and you may void your warranty.

## The CN12 bus

CN12 is the socket the OEM module (Wi-Fi or RS485) plugs into. It runs a 9600 8N1 serial protocol
over two unidirectional lines, so the ESP can transmit and receive at the same time. Measured on a
real FY-25ZDP1C:

| CN12 line | Direction | Idle | Logic |
|-----------|-----------|------|-------|
| **A** | board TX → module RX | ≈ 3.4 V | board is 3.3 V |
| **B** | module TX → board RX | ≈ 4.8 V | OEM module is 5 V |

Line B reads 4.8 V only because the OEM module drives it. Pull that module and line B becomes the
board's RX input, which happily reads a 3.3 V high. So the ESP32 wires straight in, no level shifter.

## Connections

| ESP32-S3 | | CN12 |
|----------|---|------|
| `GPIO18` (uart rx) | ← | line A (board TX) |
| `GPIO17` (uart tx) | → | line B (board RX) |
| `GND` | — | `GND` (common ground is mandatory) |

```
   Panasonic ERV main board                    ESP32-S3-DevKitC-1
   ┌──────────────────────┐                    ┌──────────────────────┐
   │               CN12   │                    │                      │
   │  line A (TX, 3.3V) ──┼───────────────────►│ GPIO18  uart rx      │
   │  line B (RX)       ◄─┼────────────────────┤ GPIO17  uart tx      │
   │  GND ────────────────┼────────────────────┤ GND                  │
   │  5V  ────────────────┼──────(see below)──►│ 5V  header pin       │
   └──────────────────────┘                    └──────────────────────┘
```

Do not run the ESP and an OEM module on CN12 together. The module drives line B at 5 V, which fights
the ESP output and back-feeds its pin. Remove the module first. While reverse-engineering you can
listen on line A only (RX, never TX) with the module still in place, since line A is 3.3 V.

## Power

During bring-up, just use the ESP's USB port.

For a permanent install with the case closed, tap the 5 V pin on CN12 and feed it to the ESP32-S3
header pin labelled **`5V`** (it feeds the on-board 3.3 V regulator). This is the same rail the OEM
module ran on, so it comfortably powers an ESP-class board.

- 5 V goes to the `5V` pin, GND to GND. Do not feed 5 V into `3V3`; that bypasses the regulator and
  can kill the board.
- Never connect USB and the CN12 5 V at the same time.

## Recovery once the case is closed

You rarely need to reopen the unit:

- OTA updates over Wi-Fi (`esphome run ... --device <ip>`).
- `safe_mode:` boots into an OTA-only mode after repeated boot failures, and there is a
  "Safe Mode (OTA recovery)" button in Home Assistant.
- The "Send Registration" button replays the boot handshake if the board ever drops the module.
- Last resort: reopen and flash over USB.
