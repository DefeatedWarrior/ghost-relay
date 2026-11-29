# Wiring

This page covers `relay8-pico`, the 8-relay unit: an ESP32-PICO-KIT V4.1
(ESP32-PICO-D4, 4 MB flash, no PSRAM) on the input header of an 8-channel
relay board, one MAX485 screw-terminal module and one WS2812B status LED.
Wi-Fi only, no Ethernet. The source of truth is
[`relay8_pico.h`](https://github.com/DefeatedWarrior/ghost-relay/blob/main/components/board/include/boards/relay8_pico.h).

![Wiring diagram for relay8-pico](images/wiring-relay8-pico.svg)

## Pins

| Function | GPIO | Notes |
|---|---|---|
| Relay 1 to 8 (IN1..IN8) | 9, 10, 5, 18, 23, 19, 22, 21 | Active low |
| DMX receive (MAX485 RO) | 26 | Through 1.2 kΩ, with 2.2 kΩ from GPIO26 to GND (5 V module) |
| DMX transmit (MAX485 DI) | 25 | Only RDM replies |
| DMX direction (DE and /RE) | 27 | High = transmit; 680 Ω from GPIO27 to GND keeps the driver off at reset |
| Status LED (WS2812B DIN) | 33 | About 330 Ω in series |
| BOOT button | 0 | Hold 10 s for a factory reset |
| Console | 1 / 3 | UART0 on the kit's CP2102N |

## Relay board power

- Relay board **VCC to 3V3**, **JD-VCC to 5 V**, and the VCC–JD-VCC
  **jumper removed**. The ESP32 then drives the opto-couplers at 3.3 V and
  the relay coils run from 5 V.
- The inputs are active low: a relay is off while its pin is high or not
  driven, so the relays stay off through reset and boot. The firmware also
  switches them off before it makes the pins outputs, on a restart, on a
  crash and during a firmware update.

## DMX

- The DMX in and out connectors are wired **in parallel** (a passive thru):
  the line carries on to the next fixture even when the unit is off.
- Because of that thru, the port never sends DMX. It can be off, a DMX input
  or an RDM responder (the default).
- Terminate the last device on the line as usual; the unit in the middle of
  a line should not be terminated.

## Pin cautions

- The PICO-D4's embedded flash uses GPIO 6, 7, 8, 11, 16 and 17 (not the
  WROOM's 6 to 11). Don't copy pins from `esp32-devkitc`.
- GPIO12 must be low at power-on (3.3 V flash).
- GPIO5 (relay 3) is a strapping pin and may pulse at boot.
- GPIO33 is also the 32 kHz crystal pin: keep the external crystal option off.
