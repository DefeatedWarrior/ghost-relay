# Ghost Relay: working rules for Claude Code

Ghost Relay is ESP32 firmware for relay units that follow wired DMX/RDM,
Art-Net and sACN (1 to 16 relays, classic ESP32 and ESP32-S3, set up in the
browser, compiled-in plugins). It started as an unmodified copy of the
Ghostlight Node firmware 1.2.1 (commit `80ee490c34d7`, first commit here).
The owner is DefeatedWarrior on GitHub. The brief, [`docs/BRIEF.md`](docs/BRIEF.md) (29 November
2026), sets the stages, decisions and open questions.
**[`docs/DESIGN.md`](docs/DESIGN.md) holds every decision since and the
current design: read it first, and update it in the same commit as the code.**
Inputs and outputs are modular drivers (29 November 2026): relays are one
output driver; analogue outputs and input drivers plug into the same interfaces. When done, Ghost Relay
goes on the DefeatedWarrior GitHub page with a browser flasher and a configurator.

## How to work

1. Work one stage at a time (Stage 0 baseline, 1 the owner's 8-relay unit, 2 any
   board set up in the web page, 3 Ethernet / expanders / ready-made boards,
   4 plugins and sensor nodes). At the end of each stage, report and **wait for
   the owner's go-ahead** before starting the next.
2. Ask the owner when unsure and the answer changes behaviour, wiring or scope.
   Offer a recommended default with each question.
3. Pin numbers and behaviour in the brief come from design work and web
   research. Nothing for the relay unit has been built or tested. Check them
   against datasheets and code, and tell the owner when something is wrong.
4. Never report anything as working on hardware unless it ran on hardware.
   Say what was compiled, what was host-tested and what still needs the bench.
   Give the owner bench checklists with expected results.
5. Warnings fail the build. Keep it that way (firmware: `CMakeLists.txt` adds
   `-Werror` for `main/` and `components/`; host tests: `-Werror`).
6. Measure image size, IRAM and free memory at every stage and add a row to
   `docs/SIZES.md`. The first target has no PSRAM and memory is tight.
7. Use the name Ghost Relay everywhere a user or a controller can see one.
   Keep `LICENSE` (with the original "Copyright (c) 2025 ThinhCNTT22" line)
   and `components/esp_dmx/LICENSE`, and the credit in `README.md`.

## Commands

ESP-IDF **v5.2.6** lives in `~/esp/esp-idf` (`tools/idf_env.sh` loads it;
`tools/build.sh` does so by itself).

```bash
make -C tests/host test                         # host unit tests + fuzz seeds (ASan, UBSan)
make -C tests/host fuzz-run FUZZ_TIME=60        # each fuzzer 60 s (Homebrew LLVM)
tools/build.sh list                             # boards
tools/build.sh relay8-pico                      # build one board (build-relay8-pico/)
tools/build.sh relay8-pico size                 # image size, DRAM, IRAM
tools/build.sh all                              # every board
BUILD_DIR=build-relay8-pico-minimal EXTRA_DEFAULTS=tools/ci/minimal.defaults \
    tools/build.sh relay8-pico                  # every feature switch off
BOARD=relay8-pico tools/check_compile.sh        # quick compile check (Arduino-ESP32 toolchain)
python3 tools/gen_web_files.py                  # after any edit in components/web_server/web_ui/
python3 tools/ui_mock.py                        # web UI against a fake node, http://localhost:8090/
```

After editing a `sdkconfig.defaults`, delete `build-<board>/sdkconfig` so the
change takes effect. CI (`.github/workflows/`) builds every board plus the
`*-minimal` builds, and runs the host tests and fuzzers.

## Conventions (from Ghostlight; `docs/DEVELOPING.md` is authoritative)

- Feature switches are `CONFIG_NODE_<X>` in `main/Kconfig.projbuild`.
  Components are always compiled; call sites are wrapped in `#if` (never
  `#ifdef`); stored settings that need the feature are mapped in
  `config_sanitize()`; add `# CONFIG_NODE_<X> is not set` to
  `tools/ci/minimal.defaults`.
- Callbacks from network and DMX tasks only read the routing table and set
  event bits; slow or stateful work runs on the main task.
- Host tests compile the components unchanged against `tests/host/stubs/`.
  No `#ifdef TEST` or stubs inside `components/` or `main/`.
- `components/esp_dmx` is vendored with local fixes marked `WIFIDMX`. Never
  replace it with upstream.
- Ghostlight's old planning documents were removed; `docs/` holds only
  Ghost Relay's own (BRIEF, DESIGN, DEVELOPING, SIZES, BENCH-STAGE1).
- Nothing published carries the owner's personal name: use "DefeatedWarrior"
  or "the owner".

## Traps to remember

- Board `relay8-pico` (ESP32-PICO-KIT V4.1, no PSRAM): the PICO-D4's flash
  uses GPIO 6, 7, 8, 11, 16, 17. GPIO 9 and 10 (relays 1 and 2) are free but
  are UART1's IO_MUX pins. GPIO5 (relay 3) is a strap. GPIO12 must be low at
  boot. GPIO33 (status LED) is also the 32 kHz crystal pin.
- Ghost Relay never sends DMX (the owner's strip-down, `docs/DESIGN.md`), and
  `relay8-pico`'s DMX in and out are wired in parallel (passive thru).
  Every board's port modes are masked to `BOARD_MODES_RECEIVE` (disabled,
  DMX input, RDM responder); `config_sanitize()`, `config_update_problem()`
  and the DMX driver (`dmx_handler_configure_port`) all refuse the rest.
  Keep all three checks. `dmx_handler.c` is receive-only; the vendored
  `esp_dmx` still has send code, never called.
- One output universe: merge slot `MERGE_SLOT_OUT` (slots exist only once
  `merge_engine_config()` made them) and one Art-Net port
  (`ARTNET_NODE_PORTS` 1). Settings files below `version` 4
  (`CONFIG_FILE_VERSION`) are migrated and saved again on load; a version 3
  file's 3 s source timeout becomes 10 s.
- Outputs are off before their pins become outputs, on restart, on a panic
  (`--wrap=esp_panic_handler`, IRAM only) and during a firmware update. Any
  new output driver must keep that (`safe`, `panic_safe`).
- `main/` (output task, LED, power-cycle reset, RDM address sync) is not
  built by the host tests: those need the bench (`docs/BENCH-STAGE1.md`).
- The host tests build as the 2-port `esp32-devkitc`
  (`tests/host/stubs/sdkconfig.h`); `test_relay8` and `test_boards_relay8`
  build the 1-port relay8-pico (`tests/host/stubs_relay8/`).
- RDM UID manufacturer ID `0x7ff0` and Art-Net `EstaMan` `0x7FF0` are ESTA's
  prototype range; a product needs the owner's own ESTA ID.
- The USB setup protocol keeps Ghostlight's `#GL` prefix so a browser flasher
  and configurator on the DefeatedWarrior GitHub page can use it.
