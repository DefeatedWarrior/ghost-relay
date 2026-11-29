# Ghost Relay design notes

Working notes for whoever picks the work up next (people or Claude). They hold
the decisions made so far and why, so a new session does not have to work
them out again. [`BRIEF.md`](BRIEF.md) is Will's brief; this file says how it
is being built. Keep it current: change it in the same commit as the code.

Status: Stage 0 done (commit `1fd7c70`). Stage 1 written, built and
host-tested, waiting for the bench and Will's go-ahead. Nothing has run on
relay hardware.

### Stage 1 progress (not committed yet)

Built for every board (full and minimal builds) and host-tested; nothing has
run on hardware. The bench checks are in [`BENCH-STAGE1.md`](BENCH-STAGE1.md).

- Ghostlight boards dropped; host tests build as `esp32-devkitc`, plus a
  `relay8-pico` variant (`tests/host/stubs_relay8/`).
- `board_hw.h` / `board_hw.c`: hardware description and pin registry. DMX,
  status LED, button, port LEDs and Ethernet read pins from it and claim
  them. The DMX driver refuses modes the board forbids (relay8-pico's port
  can never be an output, even if the settings check were bypassed), and
  so do the DMX tools (test patterns, cable test).
- `components/outputs`: `output_engine` (switch and level channels, patch),
  `output_driver.h` (driver interface), `input_driver.h` (interface only),
  `out_gpio.c` (relays), `output_drivers.c` (groups, shutdown handler, panic
  wrap; checked in the image: the panic path calls the IRAM wrapper).
  `outputs_init()` runs first in `app_main`.
- Output universes in the merge engine (contexts made on first use), routing
  from Art-Net, sACN and wired DMX, `send_to` none, the output task
  (`main/app_outputs.c`), settings and JSON (`outputs` key), Art-Net output
  ports, ArtAddress, RDM responder info (`app_config.c`: footprint, "8
  relays", category power, start address sync).
- Web: `/api/outputs`, `/api/outputs/test`, `/api/outputs/all-off`
  (`web_server/web_outputs.c`, sign-in required, 404 on a unit without
  outputs); `/api/system/info` gives `outputs` and `port_modes`. The page
  has an Outputs tab (tiles with state and source, test, all off; patch,
  switching settings, loss actions, output universes) and hides what the
  board can't use (port modes, level columns on relay-only units).
  `tools/ui_mock.py` fakes a relay8-pico by default.
- Firmware update: `web_server_hooks_t.update_started` holds every output
  off from the start of an upload until the restart (released if it fails).
- Status LED patterns and the power-cycle reset (`main/app_indicator.c`,
  `main/app_power_reset.c`).
- Tests: `test_outputs` (15), `test_boards`, `test_boards_relay8`,
  `test_relay8` (7), two new `test_merge` tests.

Not covered by host tests (in `main/`, which the host tests don't build):
the output task, the LED choice, the power-cycle count, the RDM address
sync and the web handlers. They are on the bench list.

## Will's decisions (29 November 2026)

| Question | Answer |
|---|---|
| ESTA manufacturer ID | none: keep the prototype range `0x7FF0` |
| Wired DMX against network on one universe | configurable: highest wins, wired first, network first |
| Switching levels and timing | configurable; brief's numbers are the defaults |
| Factory reset by 5 quick power cycles | yes |
| Relay board polarity (relay8-pico) | active low |
| Ghostlight's own boards (`esp-node-2rdm`, `ghostlight-rev1`) | dropped (done, Stage 1) |
| "Not affiliated" line | removed: Ghostlight is Will's own project |
| Configurator on Will's GitHub page | yes, after Stage 2; flasher after Stage 1 |
| Modular inputs and outputs | yes: "so I can do analogue outs or whatever else I need" (see below) |
| What "inputs" means | physical inputs: buttons, sensors, analogue in (input drivers), not more data protocols |

## Modular inputs and outputs

Will asked for inputs and outputs to be modules, not relay-only code, so an
analogue output (PWM, 0-10 V, a DAC) or another kind of hardware is a new
driver, not a rewrite. This brings the brief's Stage 4 plugin kinds (input,
output, publisher) forward into Stage 1's core: Stage 1 builds the interfaces
and the GPIO relay driver; later drivers plug into the same interfaces.

```
 Art-Net / sACN / wired DMX / local input drivers
                │  (sources)
                ▼
   merge engine: one slot per output universe (HTP/LTP/..., priority, sync)
                │  512 levels + state (no data / live / lost)
                ▼
   patch: output channel n <- (universe, address, 8 or 16 bit)
                ▼
   output engine: per channel, by kind
     switch: on/off levels (hysteresis), minimum time, surge delay, loss action
     level : 8/16-bit value, loss action (hold / zero / full / set value)
     + test overrides, "all off", all off before first data
                ▼
   output drivers: gpio_switch (relays), later ledc (PWM / analogue),
                   TCA9554 / 74HC595 / MCP23017 expanders, DACs ...
```

### Output channels

- An output channel has a **kind**: `switch` (a relay, a solid-state relay, a
  digital output) or `level` (analogue out, PWM, dimmer). A driver says which
  kinds its channels can be and how many channels it has.
- **Switch** settings: on level (default 128), off level (default 118, below
  the on level; between them the channel keeps its state), minimum time
  between changes (default 100 ms; a change held back is applied when the
  time ends, using the latest value), loss action (off by default, stay, on).
  Node-wide surge delay (default 0) spaces out channels switching on together.
- **Level** settings: 8 or 16 bit (16 bit takes two addresses, coarse then
  fine), loss action (hold by default, zero, full, a set value), output range
  (min and max the driver is driven between).
- Every channel is off (level 0) at power-on and until data first arrives.
  Identify never switches outputs.
- Web test switches and "all off" last 30 s, then the channel follows data
  again. "All off" ignores the minimum time; tests do not.

### Output drivers

`components/outputs/include/output_driver.h`. A driver is a const table:

- name, kinds it supports, channel count (from the hardware description);
- `init()`: claim pins and buses in the resource registry, then drive every
  channel to its safe (off) level before enabling the output;
- `write()`: set channel values (switch: 0/1, level: 0-65535);
- `safe()`: everything off, callable from the shutdown handler;
- `panic_safe()` (optional): IRAM-only, register writes, called from the panic
  handler (`-Wl,--wrap=esp_panic_handler`) so relays drop while a core dump is
  written. Only GPIO-type drivers can offer it; I2C expanders cannot.
- `health()`: false plus a message when the hardware stopped answering
  (expanders, Stage 3).

Safety: off at boot, off before `esp_restart()` (shutdown handler), off on a
panic (where the driver can), off when an OTA upload starts.

### Input drivers (Stage 4, interface from Stage 1)

An input driver reads hardware (button, motion sensor, analogue in) into
channel values of a **local input universe**. That universe is a merge source
like wired DMX (protocol `local`), so an output can be patched to it directly
and its loss action applies if the input stops. It can also be sent to the
network or down a DMX cable (sensor node). Input drivers do not run in DMX
tasks, and a stalled one must not stop output control. Classic ESP32: no ADC2
pins while Wi-Fi is on.

## Stage 1 design (relay8-pico)

1. **Hardware description** (`components/board`, `board_hw.h`): one struct
   filled from the board header: DMX ports (pins, allowed modes, default mode,
   default send-to), output drivers and their pins and polarity, status LED,
   button, Ethernet, reserved pins (flash, console), strap pins. Nothing
   outside the board layer uses pin macros. Stage 2 fills the same struct from
   a JSON file instead.
2. **Resource registry**: `board_pin_claim(gpio, owner)` refuses reserved pins
   and pins already claimed, with the owner in the message.
3. **Output universes**: up to 4. Each: enabled, Art-Net Port-Address, sACN
   universe, protocol mode, merge mode, input (both / wired / network), wired
   port, precedence. Precedence is the wired source's merge priority: 100
   (highest wins), 201 (wired first), 1 (network first). They use merge
   engine slots after the DMX ports; merge contexts (~9.6 KB each) are
   allocated only when used, and only for DMX ports that can output, because
   relay8-pico has no PSRAM. Merge loss for these slots is "hold last look";
   the output engine applies each channel's own loss action. On wired DMX
   loss (1 s) the wired source is removed straight away (`terminated`).
   Default: universe 1 enabled, Art-Net 0, sACN 1, wired DMX from port 1.
4. **Patch**: consecutive from a start address on one universe, or custom per
   channel (universe, address). RDM start address = consecutive start. An
   RDM SET of the start address is copied into the patch (main task, checked
   once a second and before every apply, so applying never undoes it). With a
   custom patch the responder reports channel 1's address and an RDM SET is
   refused and put back (it would otherwise wipe the custom patch). The
   esp_dmx driver also keeps the address in its own NVS; the settings win at
   every port start.
5. **Output task**: core 1, priority 10, watchdog, wakes on new data or sync,
   else every 20 ms.
6. **DMX port on relay8-pico**: RDM responder by default, send-to `none`
   (new): it does not re-broadcast the desk. Only disabled, input and RDM
   responder allowed; tester roles off/receive only; DMX tools never transmit.
7. **RDM**: one personality, footprint = number of channels the patch uses,
   product category power control, start address 1 to (513 - footprint),
   software version label with the version, identify blinks the LED.
8. **Art-Net**: ArtPollReply lists output universes as output ports (bind
   index after the DMX ports). ArtAddress SwOut, merge commands; AcFail maps
   Hold to stay, Zero to off, Full to on.
9. **sACN**: join output universes; data universes before sync universes;
   limit 8.
10. **Status LED** (WS2812B), first that applies: identify white fast
    blink; Art-Net mute off; power-up count orange fast blink; fault
    (output driver or network error) red fast blink; safe mode red slow
    blink; setup needed purple slow blink; receiving green; signal lost
    amber slow blink; no data (network up) blue breathing; starting light
    blue. Relay units skip Ghostlight's white flash per packet. Checked once
    a second from the main loop, set only when the pattern changes.
11. **Power-cycle reset**: NVS counter (`ghostrelay`/`pwr_ups`) of start-ups
    where the power was really gone: an `RTC_NOINIT` marker is missing. A
    reset that keeps RTC memory (crash, watchdog, software, a shallow
    brown-out) clears the count, so a sagging supply can't wipe the
    settings; so does running 3 s. The 5th quick power-up resets the
    settings and restarts (outputs off throughout). The LED blinks orange
    fast while the count is 2 or more.
12. **Web page**: channel states and values, source status, patch, switching
    settings, loss actions, test switches (sign-in), all off; settings the
    board cannot use are hidden. Saving must not flicker unaffected channels.
13. **Host tests**: output engine (thresholds, minimum time, surge, loss
    actions, boot state, tests, all off), patch limits, settings sanitising,
    a 1-port relay8-pico build of the settings code (`test_relay8`), and a
    pin-conflict check of every board header.

## Traps found so far

- PICO-D4 flash pins are 6, 7, 8, 11, 16, 17 (not the WROOM's 6-11). GPIO 9
  and 10 are free but are UART1's IO_MUX pins: esp_dmx sets its own pins, so
  it never claims them. GPIO5 (relay 3) is a strap and may pulse at boot.
  GPIO12 must be low at power-on. GPIO33 is the 32 kHz crystal pin.
- The PICO-D4 datasheet's strapping table is still to be checked.
- Core dump to flash is on: without the panic hook, relays would hold their
  state for the seconds the dump takes.
- ESP-IDF demotes some warnings; `CMakeLists.txt` turns them back into errors.
- Host tests assume 2 ports (`test_artnet`, `test_config`, `test_merge` use
  port 2); they now build as `esp32-devkitc`.

## Later

- Flasher on Will's GitHub page after Stage 1; configurator (builds, imports,
  exports and sends the hardware and settings file over USB, `#GL` setup
  protocol) after Stage 2.
- Stage 3 drivers: TCA9554, 74HC595, MCP23017, LAN8720, W5500 on S3 boards.
- Stage 4: input drivers, publishers (OSC, MQTT, HTTP), sensor node,
  `docs/PLUGINS.md`, a template plugin, one debounced digital input example.
