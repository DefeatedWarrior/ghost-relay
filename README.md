# Ghost Relay

![Ghost Relay](wiki/images/hero.svg)

ESP32 firmware for relay units that follow wired DMX/RDM, Art-Net and sACN.
It is meant to cover relay boards with 1 to 16 relays on the classic ESP32 and
the ESP32-S3, set up in the browser, with compiled-in plugins for sensors and
other hardware.

Ghost Relay is built on the
[Ghostlight Node firmware](https://github.com/DefeatedWarrior/ghostlight-node-firmware)
(version 1.2.1, commit `80ee490c34d7`). See [Credits and licence](#credits-and-licence).

Install it from the [browser flasher](https://defeatedwarrior.github.io/flasher.html#ghost-relay).
The user guide is the [wiki](wiki/Home.md), also on the
[project page](https://defeatedwarrior.github.io/projects/ghost-relay/wiki-home.html).

## Status

**Version 1.0.1 (a glitch filter for wired DMX and a log line for each relay switch, bench check to do). Stage 1 is done: relay output for `relay8-pico`, stripped
down to a simple receiver (one universe, one page), passed the bench
checklist on the first unit** ([`docs/BENCH-STAGE1.md`](docs/BENCH-STAGE1.md),
29 November 2026). Other boards build and are host-tested; they get relays
in Stage 2.

| Stage | What it adds | State |
|---|---|---|
| 0 | Baseline copy, rename, `relay8-pico` build | done (compile and host tests only) |
| 1 | Relay output on the 8-relay unit: relay engine, patch, switching thresholds, loss actions, RDM responder, web page, status LED | done: 1.0.0, bench checklist passed on the first unit |
| 2 | Any board set up in the web page: one image per chip family | not started |
| 3 | Ethernet (W5500, LAN8720), I2C and shift-register relay drivers, ready-made boards | not started |
| 4 | Plugins and sensor nodes | not started |

Ghost Relay only receives: Art-Net, sACN and wired DMX drive the relays on
one universe from one start address. No board sends DMX or re-sends data to
the network. A DMX port can be off, a DMX input or an RDM responder (the
default); RDM replies are the only time it transmits. On `relay8-pico` the
DMX in and out connectors are wired straight through.

Firmware updates: System → Firmware update on the web page, with the
`*-ota.bin` image (not a full or factory image).

## First target: `relay8-pico`

An ESP32-PICO-KIT V4.1 (ESP32-PICO-D4, 4 MB flash, no PSRAM) on an
8-channel relay board, with one MAX485 module and one WS2812B. Wi-Fi only.

| Function | GPIO |
|---|---|
| Relays 1 to 8 (IN1..IN8, active low) | 9, 10, 5, 18, 23, 19, 22, 21 |
| DMX receive (MAX485 RO) | 26 |
| DMX transmit (DI) | 25 |
| DMX direction (DE and /RE) | 27, high = transmit |
| Status LED (WS2812B) | 33 |
| Console | 1 / 3 (UART0) |

Wiring notes and pin cautions are in
[`components/board/include/boards/relay8_pico.h`](components/board/include/boards/relay8_pico.h).

Other boards that build: `esp32-devkitc` (classic ESP32, W5500, 2 DMX ports)
and `esp32s3-devkitc` (2 DMX ports, Wi-Fi only). Neither has relays.

## Building

You need ESP-IDF **v5.2.6** in `~/esp/esp-idf`.

```bash
tools/build.sh list                       # boards you can build
tools/build.sh relay8-pico                # build one board
tools/build.sh relay8-pico -p PORT flash monitor
tools/build.sh all                        # every board
make -C tests/host test                   # host unit tests and fuzz seeds (no ESP-IDF)
```

Warnings fail the build, in the firmware and in the host tests.
[`docs/DEVELOPING.md`](docs/DEVELOPING.md) is the developer guide: boards,
feature switches, code layout, tests, CI and releases;
[`docs/DESIGN.md`](docs/DESIGN.md) records the design and its decisions.

## Credits and licence

Ghost Relay is released under the MIT licence (see [`LICENSE`](LICENSE)). It
keeps the original copyright notice, "Copyright (c) 2025 ThinhCNTT22", with
Ghost Relay's own line beside it.

- **Ghostlight Node firmware** (same author):
  [DefeatedWarrior/ghostlight-node-firmware](https://github.com/DefeatedWarrior/ghostlight-node-firmware),
  MIT licence. Ghost Relay started as an unmodified copy of version 1.2.1 at
  commit `80ee490c34d73a9f3f4c4f2a9015a72b682de308`. The network receivers,
  merge engine, DMX/RDM handler, network manager, web
  server, diagnostics, tests and build tools all come from it.
- **esp_dmx** by Mitch Weisbrod, MIT licence
  ([`components/esp_dmx/LICENSE`](components/esp_dmx/LICENSE)). Vendored
  with Ghostlight's local fixes (marked `WIFIDMX`). Do not replace it with
  upstream.
- **cJSON** (host tests only), MIT licence
  ([`tests/host/third_party/cJSON/LICENSE`](tests/host/third_party/cJSON/LICENSE)).
