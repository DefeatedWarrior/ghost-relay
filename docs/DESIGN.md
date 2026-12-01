# Ghost Relay design notes

Working notes for whoever picks the work up next (people or Claude). They hold
the decisions made so far and why, so a new session does not have to work
them out again. [`BRIEF.md`](BRIEF.md) is the owner's brief; this file says how it
is being built. Keep it current: change it in the same commit as the code.

Status: Stage 0 done (commit `1fd7c70`). Stage 1 written, built and
host-tested, and flashed once on the owner's unit. After that flash the owner asked for
the strip-down below. The strip-down runs on the unit (29 November 2026:
the owner reports it working; a 12-minute log showed two Art-Net sources
merged, steady memory, and the 3 s timeout that led to the 10 s default).
The owner then ran the full bench checklist on the unit with 1.0.0-beta.1
(the 10 s build): every check passed (29 November 2026). Released as 1.0.0.

### Stage 1 progress

Built for every board (full and minimal builds) and host-tested. On
`relay8-pico` the bench checks in [`BENCH-STAGE1.md`](BENCH-STAGE1.md) all
passed (29 November 2026, reported by the owner).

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
sync and the web handlers. The bench checklist covered them, and they passed.

## The owner's decisions (29 November 2026)

| Question | Answer |
|---|---|
| ESTA manufacturer ID | none: keep the prototype range `0x7FF0` |
| Wired DMX against network on one universe | configurable: highest wins, wired first, network first |
| Switching levels and timing | configurable; brief's numbers are the defaults |
| Factory reset by 5 quick power cycles | yes |
| Relay board polarity (relay8-pico) | active low |
| Ghostlight's own boards (`esp-node-2rdm`, `ghostlight-rev1`) | dropped (done, Stage 1) |
| "Not affiliated" line | removed: Ghostlight is the owner's own project |
| Configurator on the DefeatedWarrior GitHub page | yes, after Stage 2; flasher after Stage 1 |
| Modular inputs and outputs | yes: "so I can do analogue outs or whatever else I need" (see below) |
| What "inputs" means | physical inputs: buttons, sensors, analogue in (input drivers), not more data protocols |

### Strip-down (29 November 2026, after the first flash)

"A lot of the stuff that's in Ghostlight Node is Ghostlight Node stuff, and I
don't need it in Ghost Relay. It needs to be more simple." Ghost Relay is a
receiver: Art-Net, sACN and the DMX XLR in, relays (and later other output
drivers) out.

| Question | Answer |
|---|---|
| DMX → network (Art-Net / sACN transmitter, input ports' send-to) | removed |
| Wired DMX | kept: drives the outputs and answers RDM (start address, identify) |
| DMX output (network → DMX out, Ghostlight's node job) | removed on every board: ports are off, DMX input or RDM responder |
| Scenes, DMX tools, DMX tester mode, channel rules, signal check / other nodes | removed |
| RDM controller ("RDM finder") | removed |
| RDM over Art-Net | The owner chose to keep it, but the bridge only reaches fixtures through RDM controller ports, which no longer exist, so it is removed. The unit itself answering ArtTod / ArtRdm is a later feature. |
| Output universes | one: Art-Net and sACN universe, start address, wired against network |
| Web page | one simple page: universe and DMX address at the top, the relays (state, test, name), switching settings folded away; then network and system |

How it is built (compiled for every board and
host-tested, nothing on hardware):

- **Board layer**: `fill()` masks every port's modes with
  `BOARD_MODES_RECEIVE`, so no board can offer DMX output or RDM controller
  whatever its header says. Default mode RDM responder. `send_to` and
  `board_port_can_output()` are gone. The three checks stay:
  `config_sanitize()` (a refused mode becomes the board's default),
  `config_update_problem()` (the web API is told "off, a DMX input or an RDM
  responder") and `dmx_handler_configure_port()`.
- **Settings** (JSON `version` 3, 4 since the source timeout change): a port has only `mode`; `outputs.universe`
  is one object (`artnet`, `sacn`, `protocol_mode`, `merge_mode` HTP or LTP,
  `from`, `wired_port`, `precedence`); the patch has a start address and a
  list of plain addresses; `merge` has only `timeout_seconds`; no tester,
  `sacn_priority` or merge loss. A file below version 3 (Ghostlight, Stage
  1) is read and saved again: the old patch universe picks which of the four
  `universes` becomes the one, and custom entries on another universe become
  "not patched".
- **Merge engine**: 2 slots, made on `merge_engine_config()` only;
  `MERGE_SLOT_OUT` (1) is the output universe. Slot 2 is unused.
- **Art-Net**: one port (`ARTNET_NODE_PORTS` 1, bind index 1), the output
  universe; ArtAddress only for that port.
- **main/**: `app_routing.c` routes Art-Net, sACN and the wired port into
  `MERGE_SLOT_OUT`; no transmitters, scenes, tester, source monitor or RDM
  bridge. `app_drop_wired()` removes a stopped port's source.
- **DMX driver**: `dmx_handler.c` is receive-only (clean-up, same day):
  one input task per port, which forwards level frames, answers RDM as a
  responder, keeps the input analyser and reports loss. The output task,
  RDM discovery and controller, bus lock, break/MAB sniffer and frame
  source are gone, with `tools/artnet_rdm_test.py` and the driver's
  `TESTING.md`. It still refuses the sending modes. The vendored `esp_dmx`
  keeps its own send and controller code (never called).
- **Web**: `components/web_server/web_ui/` is a new single page (about 12 KB
  gzipped): DMX address (Art-Net, sACN, start, follow, protocol), relays
  (name, address, level, state, test on/off/release, all off, "Switching
  settings" folded), DMX port, network, system (firmware upload, sign-in,
  restart, log, factory reset). The websocket is off; the page polls
  `/api/outputs` every second. The upload refuses files named factory, full
  or merged and asks for the `-ota.bin`. `tools/ui_mock.py` fakes the slim
  API.
- **Status LED brightness** (29 November 2026): `node_info.led_brightness`
  0 (off) to 100 %, default 100. `led_manager_set_brightness()` scales every
  colour on a square curve (50 % looks about half) and never rounds a lit
  colour to black; applied before the LED starts and on every apply. A
  slider in System → Unit saves on release. Identify always blinks at full
  brightness (`led_manager_set_custom_full()`), so a dimmed unit can still
  be found.
- **Art-Net senders on one computer** (the owner's relays toggled with two
  programs on one laptop): the merge engine told Art-Net sources apart by
  IP address only, so two programs were one source whose levels flipped
  every packet. `merge_input_t.sender` (UDP source port << 8 | ArtDmx
  Physical) now splits them; each has its own sequence numbers and they
  merge HTP/LTP like any two sources. ArtSync is still ignored while more
  than one source contributes. `test_merge` has the case (it failed before
  the fix).
- **Removed components and files**: the Art-Net/sACN transmitters, scenes,
  DMX tools, tester, port rules, source monitor, RDM bridge, their web
  routes and their host tests.

## Modular inputs and outputs

The owner asked for inputs and outputs to be modules, not relay-only code, so an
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
3. **Output universe** (one since the strip-down; Stage 1 had up to 4):
   Art-Net Port-Address, sACN universe, protocol mode, merge mode, input
   (both / wired / network), wired port, precedence. Precedence is the wired source's merge priority: 100
   (highest wins), 201 (wired first), 1 (network first). It uses merge
   slot `MERGE_SLOT_OUT`; merge contexts (~9.6 KB each) are allocated only
   when configured, because relay8-pico has no PSRAM. Merge loss for these slots is "hold last look";
   the output engine applies each channel's own loss action. On wired DMX
   loss (1 s) the wired source is removed straight away (`terminated`).
   Default: Art-Net 0, sACN 1, wired DMX from port 1.
4. **Patch**: consecutive from a start address, or custom per channel (an
   address, 0 = not patched). RDM start address = consecutive start. An
   RDM SET of the start address is copied into the patch (main task, checked
   once a second and before every apply, so applying never undoes it). With a
   custom patch the responder reports channel 1's address and an RDM SET is
   refused and put back (it would otherwise wipe the custom patch). The
   esp_dmx driver also keeps the address in its own NVS; the settings win at
   every port start.
5. **Output task**: core 1, priority 10, watchdog, wakes on new data or sync,
   else every 20 ms.
6. **DMX port on relay8-pico**: RDM responder by default. Only disabled,
   input and RDM responder allowed (every board since the strip-down).
7. **RDM**: one personality, footprint = number of channels the patch uses,
   product category power control, start address 1 to (513 - footprint),
   software version label with the version, identify blinks the LED.
8. **Art-Net**: ArtPollReply lists the output universe as the one output
   port (bind index 1). ArtAddress SwOut, merge commands; AcFail maps
   Hold to stay, Zero to off, Full to on.
9. **sACN**: join the output universe, then its sources' sync universes;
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
12. **Web page**: since the strip-down one simple page (see "Strip-down").
    Saving must not flicker unaffected channels.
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
- Host tests build as `esp32-devkitc` (2 DMX ports); `test_relay8` and
  `test_boards_relay8` build the 1-port relay8-pico. Since the strip-down
  `test_artnet` uses one Art-Net port and `test_merge` configures both merge
  slots in `reset()`.

## First release: 1.0.0-beta.1 (29 November 2026)

- `PROJECT_VER` 1.0.0-beta.1, tag `v1.0.0-beta.1`: a GitHub pre-release,
  which the flasher's sync workflow picks up. v1.0.0 follows once the
  bench checklist passes on the unit.
- Only `relay8-pico` is released. `# release: no` in a board's
  `sdkconfig.defaults` keeps it out of releases and the flasher;
  `esp32-devkitc` and `esp32s3-devkitc` have it until they get relays
  (Stage 2). CI still builds them.

## Wired DMX glitch filter and the switch log: 1.0.1 (1 December 2026)

The owner saw relays click now and then. Two logs: a stray Art-Net sender
(10.2.70.58, no name, universe 0) joined for three minutes, merged highest
wins with the wired DMX; after it went, the wired line (not terminated) was
the only source and the clicks went on. A relay switched on the first frame
at "On at" or above, so one frame changed by noise (DMX has no checksum;
the 5 framing errors in the log were only the ones the UART could see)
clicked it for the 100 ms hold.

- **Glitch filter** (`components/dmx_handler/dmx_glitch.c`, wired input
  only: network packets have UDP checksums). Per slot: a level within 32 of
  the frame before is steady; a slot follows the line once it has been
  steady for 3 frames in a row. A jump is taken on its third frame (about
  46 ms late at 44 frames a second), a fade of up to 32 a frame is followed
  at once, a one- or two-frame jump never gets through. Jumps that go
  straight back are counted (`glitches` in the port stats; the 30 s log
  line says "glitches kept out"). After a signal loss it starts again from
  zero. 1 KB per DMX port. Not a setting: the delay is far below a relay's
  own and a console fade never trips it.
- **Switch log** (`main/app_outputs.c`): one line for every relay that
  switches, with the reason, and for DMX the level, the address and what
  each source in the output sends there
  (`merge_engine_slot_sources()`), for example
  `Relay 3 on: level 200 at address 3 (DMX in 200, Art-Net 10.2.70.58 0)`.
  Only switch channels: level outputs would fill the log.
- The bench check for 1.0.1 (BENCH-STAGE1.md, 2.13 to 2.15) has not run.
  The line still wants terminating.

## Release 1.0.0 (29 November 2026)

- The owner ran the whole of `BENCH-STAGE1.md` on the first unit with
  1.0.0-beta.1 and every check passed. Same code, `PROJECT_VER` 1.0.0, tag
  `v1.0.0`: a full release, which the flasher's sync picks up.
- Stage 1 ends here. Stage 2 waits for the owner's go-ahead.

## Source timeout (29 November 2026, after a bench log)

Two Art-Net programs on one computer, over Wi-Fi: each repeated unchanged
levels only about every 1.3 s, and one was dropped once by the 3 s source
timeout and came back a second later. While it was gone the relays followed
the other source alone (a relay only it held on would have dropped).

- `merge.timeout_seconds` defaults to 10 s (`CONFIG_MERGE_TIMEOUT_DEFAULT`),
  still 1-60 s on the web page ("Source lost after").
- Settings file version 4. A version 3 (or older) file with the old 3 s
  default gets 10 s and is saved again; any other value is kept.
- sACN sources are lost after 2.5 s at most (E1.31 network data loss,
  `MERGE_SACN_TIMEOUT_US`); Art-Net and wired DMX use the setting. Wired DMX
  also has its own 1 s signal loss in the driver.
- Trade-off: when every network source stops, the relays' loss action
  starts after 10 s instead of 3 s.
- The merge engine's log names slot 1 "Output universe" instead of "Port 1".

## Browser flasher (29 November 2026, published with 1.0.0-beta.1)

- A **Ghost Relay** tab on `flasher.html` of DefeatedWarrior.github.io, next
  to Ghostlight Node, plus `projects/ghost-relay.html` and a home-page card.
  Step 1 installs the full image with ESP Web Tools; step 2 sets the unit up
  over USB (`#GL` protocol, `flasher/ghost-relay.js`): name, admin password,
  Wi-Fi and own network, DMX address (Art-Net / sACN universe, start
  address, follow, protocol) and the port mode (off, DMX input, RDM
  responder). Relays and switching stay on the unit's web page.
- The site's `ghost-relay-firmware.yml` copies the newest release,
  pre-releases included, into `flasher/ghost-relay/`. The first release is
  meant to be a pre-release.
- Nothing published carries the owner's name: "DefeatedWarrior" where a
  name is needed (LICENSE), board descriptions without one.
- Tested against a local copy of the site with images from local builds and
  a fake serial port; no install or USB setup has run on a real unit.

## User wiki (29 November 2026)

- `wiki/` holds the user guide as GitHub-wiki-style Markdown: Home,
  Getting Started, Wiring, Using the Unit, DMX and Network, Status LED,
  Updating, Reset and Recovery, Troubleshooting, FAQ, Status and Known
  Issues, Roadmap; `_Sidebar.md` sets the order and groups.
- The site renders it with `tools/render_wiki.py ghost-relay <wiki dir>`
  into `projects/ghost-relay/*.html`, the project page's documentation
  list, `docs.html` and the search index. Re-run it after editing `wiki/`.
- Facts in the wiki come from the code (defaults, LED states, resets,
  limits). Change the wiki in the same commit as behaviour it describes.
- `wiki/images/`: hand-drawn SVG diagrams (signal flow, `relay8-pico`
  wiring, status LED, banner) and screenshots of the web page taken from
  `tools/ui_mock.py` (which now shows the real `PROJECT_VER` and the
  firmware's 0 ms switch-on delay). Retake the screenshots when the page
  changes. No photos of the real unit yet.

## Later

- Configurator (builds, imports, exports and sends the hardware and settings
  file over USB, `#GL` setup protocol) after Stage 2.
- Stage 3 drivers: TCA9554, 74HC595, MCP23017, LAN8720, W5500 on S3 boards.
- Stage 4: input drivers, publishers (OSC, MQTT, HTTP), sensor node,
  `docs/PLUGINS.md`, a template plugin, one debounced digital input example.
