# Ghost Relay

ESP32 firmware for relay units that follow wired DMX/RDM, Art-Net and sACN.
It is meant to cover relay boards with 1 to 16 relays on the classic ESP32 and
the ESP32-S3, set up in the browser, with compiled-in plugins for sensors and
other hardware.

Ghost Relay is Will's relay firmware, built on his own
[Ghostlight Node firmware](https://github.com/DefeatedWarrior/ghostlight-node-firmware)
(version 1.2.1, commit `80ee490c34d7`). See [Credits and licence](#credits-and-licence).

## Status

**Stage 0: baseline. There is no relay output yet, and nothing in this
repository has been built or tested on relay hardware.**

What Stage 0 holds: Ghostlight's firmware, renamed to Ghost Relay, plus a
build profile for the first target, `relay8-pico`. Everything below compiles
and the host tests pass. None of it has run on the relay unit.

| Stage | What it adds | State |
|---|---|---|
| 0 | Baseline copy, rename, `relay8-pico` build | done (compile and host tests only) |
| 1 | Relay output on Will's 8-relay unit: relay engine, patch, switching thresholds, loss actions, RDM responder, web page, status LED | not started |
| 2 | Any board set up in the web page: one image per chip family | not started |
| 3 | Ethernet (W5500, LAN8720), I2C and shift-register relay drivers, ready-made boards | not started |
| 4 | Plugins and sensor nodes | not started |

**Do not flash the Stage 0 `relay8-pico` image onto a unit connected to a DMX
line.** Its DMX port still defaults to DMX output, as Ghostlight's ports do.
On `relay8-pico` the DMX in and out connectors are wired straight through, so
the node would transmit against the desk. Stage 1 limits that port to
disabled, DMX input or RDM responder.

## First target: `relay8-pico`

An ESP32-PICO-KIT V4.1 (ESP32-PICO-D4, 4 MB flash, no PSRAM) on an
8-channel relay board, with one MAX485 module and one WS2812B. Wi-Fi only.

| Function | GPIO |
|---|---|
| Relays 1 to 8 (IN1..IN8) | 9, 10, 5, 18, 23, 19, 22, 21 (from Stage 1) |
| DMX receive (MAX485 RO) | 26 |
| DMX transmit (DI) | 25 |
| DMX direction (DE and /RE) | 27, high = transmit |
| Status LED (WS2812B) | 33 |
| Console | 1 / 3 (UART0) |

Wiring notes and pin cautions are in
[`components/board/include/boards/relay8_pico.h`](components/board/include/boards/relay8_pico.h).

Other boards that build: `esp32-devkitc` (classic ESP32), `esp32s3-devkitc`,
and Ghostlight's own `esp-node-2rdm` and `ghostlight-rev1`.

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
feature switches, code layout, tests, CI and releases. The other planning
documents under `docs/` come from Ghostlight and are out of date.

## Credits and licence

Ghost Relay is released under the MIT licence (see [`LICENSE`](LICENSE)). It
keeps the original copyright notice, "Copyright (c) 2025 ThinhCNTT22", with
Ghost Relay's own line beside it.

- **Ghostlight Node firmware** (Will's own project):
  [DefeatedWarrior/ghostlight-node-firmware](https://github.com/DefeatedWarrior/ghostlight-node-firmware),
  MIT licence. Ghost Relay started as an unmodified copy of version 1.2.1 at
  commit `80ee490c34d73a9f3f4c4f2a9015a72b682de308`. The network receivers
  and transmitters, merge engine, DMX/RDM handler, network manager, web
  server, diagnostics, tests and build tools all come from it.
- **esp_dmx** by Mitch Weisbrod, MIT licence
  ([`components/esp_dmx/LICENSE`](components/esp_dmx/LICENSE)). Vendored
  with Ghostlight's local fixes (marked `WIFIDMX`). Do not replace it with
  upstream.
- **cJSON** (host tests only), MIT licence
  ([`tests/host/third_party/cJSON/LICENSE`](tests/host/third_party/cJSON/LICENSE)).
