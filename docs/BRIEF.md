# Ghost Relay firmware brief: network and DMX relay node

For Claude Code. From the owner. Written 29 November 2026. Product name: **Ghost Relay**. Repository and file name form: `ghost-relay`.

(Kept here as the plan of record, with the owner's name taken out. Answers and changes agreed with the owner since are noted in the stage reports and in `CLAUDE.md`.)

## 1. Goal

Build professional-quality ESP32 firmware for relay units that follow wired DMX/RDM, Art-Net and sACN. It must grow to cover many relay boards (1 to 16 relays), set up in the browser, with plugins for sensors and other hardware. Borrow from Ghostlight's firmware rather than starting again.

The first target is the owner's own 8-relay unit. Get it working before anything else.

## 2. Decisions the owner has made

| Topic | Decision |
|---|---|
| Operating modes | Wired DMX/RDM relay pack, and network relays (Art-Net, sACN) |
| Hardware range | 1 to 16 relays; classic ESP32 and ESP32-S3; ready-made relay boards; expander-driven boards; modular plugins |
| Ethernet | W5500 and LAN8720, as well as Wi-Fi |
| Board setup | In the web page |
| Plugins | Code modules, compiled in, switched on in the web page. No on-device scripting and no web rule builder |
| Sensor readings | Switch relays directly, reach the lighting desk, reach show software (OSC, MQTT, HTTP), show on the web page |
| Sensor link | From another ESP32, as DMX values, over the network or down a DMX cable (selectable) |
| Signal loss | Set per relay: off, stay, or on. Default off |
| Switching | Adjustable on and off levels, with a minimum time between switches |
| Order of work | The owner's 8-relay unit first |

Specific sensors are not chosen yet. Make the plugin system generic and prove it with one simple example.

## 3. How to work

1. Work one stage at a time (sections 7 to 10). At the end of each stage, report and wait for the owner's go-ahead.
2. Ask the owner when you are unsure and the answer changes behaviour, wiring or scope. Offer a recommended default with each question.
3. Pin numbers and behaviour in this brief come from design work and web research. **Nothing for the relay unit has been built or tested.** Check against datasheets and code, and tell the owner if something here is wrong.
4. Never report anything as working on hardware unless it was run on hardware. Say what was compiled, what was host-tested and what still needs the bench. Give the owner bench checklists with expected results.
5. Warnings fail the build. Keep it that way.
6. Create a `CLAUDE.md` in Stage 0 holding these working rules and the build and test commands.

## 4. Source code to borrow from

- Repository: https://github.com/DefeatedWarrior/ghostlight-node-firmware
- Reviewed at commit `80ee490c34d73a9f3f4c4f2a9015a72b682de308` (version 1.2.1)
- ESP-IDF **v5.2.6**
- The companion `ghostlight-node` repository holds hardware only. Do not need it.

**Licence.** MIT, "Copyright (c) 2025 ThinhCNTT22". Keep `LICENSE` and that notice, add the owner's own line beside it, and credit the source in the README. Keep `components/esp_dmx/LICENSE` too. Use the name Ghost Relay everywhere a user or a controller can see one (hostname and AP name such as `GhostRelay-A1B2`, Art-Net names, RDM labels, web page). Ghost Relay is a separate project: the README must say it is based on Ghostlight's firmware and is not affiliated with or endorsed by its author.

**Start by copying the whole repository at that commit into a new one**, then adapt. Do not hand-pick files: the components depend on each other. `docs/DEVELOPING.md` is the authoritative guide; older planning documents in the repository are out of date.

### Reuse

Art-Net and sACN receivers and transmitters, merge engine, DMX/RDM handler and vendored `esp_dmx` (it carries local fixes marked `WIFIDMX`; do not replace it with upstream), network manager with Wi-Fi fallback and captive portal, config manager, web server with login and OTA, LED manager, diagnostics, boot-loop guard, USB setup, host tests and fuzzers, build tools and CI.

### Keep its conventions

- Feature switches `CONFIG_NODE_<X>`: components are always compiled, call sites are wrapped in `#if` (not `#ifdef`), settings are mapped in `config_sanitize()`, and the switch is added to `tools/ci/minimal.defaults`.
- Web UI sources are embedded with `python3 tools/gen_web_files.py`.
- Tests and tools: `make -C tests/host test`, `tools/check_compile.sh`, `tools/build.sh <board>`, `tools/ui_mock.py`.

### Gaps and traps found in the code

| Where | What matters |
|---|---|
| Whole project | There is no relay output of any kind |
| `main/app_routing.c` | Network data is routed only to ports in an output mode. A port in RDM responder mode ignores Art-Net and sACN. Relays need their own destination, not a borrowed DMX port |
| `app_update_sacn_groups()` | Joins multicast groups for output ports only. Add the relay universes |
| `merge_engine.c` | Sized to `CONFIG_DMX_PORTS` (`MERGE_PORTS`). Extend it to cover relay universes |
| `artnet_receiver.h`, `app_artnet.c` | `ARTNET_NODE_PORTS` is the DMX port count. ArtPollReply must advertise relay universes as outputs so controllers find the node and unicast to it. Check what ArtAddress does for them |
| `sacn_receiver.h` | `SACN_MAX_UNIVERSES` is 8 |
| `config_manager.c`, `port_defaults()` | Ports default to DMX **output**. That is unsafe on the owner's unit (section 5) |
| `dmx_handler.c`, `install_driver()` | Only personality is "Full universe", 512; product category is data; labels say ESP-NODE-2RDM |
| Merge defaults | Loss behaviour is hold last look; source timeout 3 s. DMX input loss is declared after 1 s. On DMX loss, remove that source from the relay merge straight away (`terminated`) |
| `app_indicator.c` | Factory reset relies on the GPIO0 button |
| `network_manager` | W5500 only (driver, MAC setup, watchdog) |
| `components/board` | Pins and port count are compile-time macros. Only 1 to 4 DMX ports are allowed, and every existing board uses 2, so test 1. Stage 2 also needs boards with none |
| Classic ESP32 | The author's table says the 1.2.0 release boots and answers Art-Net on a DevKitC, but **DMX ports are not checked**. Treat DMX and RDM on ESP32 as unproven |
| Memory | Tight even on the author's PSRAM board (low-water mark about 17 KB under load). The first target has no PSRAM. Measure at every stage |
| `sdkconfig.defaults` | RDM manufacturer ID `0x7ff0` is in the prototype range. A product needs the owner's own ESTA ID |

## 5. First target: board `relay8-pico`

ESP32-PICO-KIT V4.1 (ESP32-PICO-D4, 4 MB flash, no PSRAM) sitting on an 8-channel relay board's input header, one MAX485 screw-terminal module, one WS2812B.

| Function | GPIO | Circuit |
|---|---|---|
| Relay 1 to 8 (IN1..IN8) | 9, 10, 5, 18, 23, 19, 22, 21 | Relay board VCC to 3V3, JD-VCC to 5 V, jumper removed. Expected active low |
| DMX receive (MAX485 RO) | 26 | 1.2 kΩ in series, 2.2 kΩ from GPIO26 to GND (5 V module) |
| DMX transmit (DI) | 25 | direct |
| Direction (DE and /RE joined) | 27 | 680 Ω to GND; high = transmit |
| Status LED (WS2812B DIN) | 33 | about 330 Ω in series |
| Console | 1, 3 | UART0 |

Hardware facts that shape the firmware:

- GPIO 6, 7, 8, 11, 16 and 17 serve the internal flash. GPIO 9 and 10 are free on the PICO-D4. Ghostlight's DevKitC profile uses 16 and 17, so **do not copy its pins**.
- Use DIO flash mode. Make the first bench test prove that GPIO 9 and 10 switch relays without upsetting flash access.
- GPIO 9 and 10 are also UART1's native pins. Always set DMX pins explicitly and check that nothing claims the native ones.
- GPIO5 is a strapping pin and may pulse at boot. Set each relay's off level before enabling the output, then check all eight for clicks at power-on, reset and flashing.
- DMX in and DMX out XLRs are wired in parallel (passive thru). This port must never send DMX frames: allow only disabled, DMX input and RDM responder, enforce it in `config_sanitize()`, and default to RDM responder. RDM replies are the only time it transmits.
- With /RE joined to DE, RO floats while transmitting, so the 2.2 kΩ resistor pulls GPIO26 low. Check on a scope or logic analyser that RDM replies do not cause false breaks or receive errors afterwards.
- The module's 120 Ω terminator and its two bias resistors are planned for removal. Check that an unplugged or idle line does not cause error storms.
- In the finished case the micro-USB socket and BOOT button cannot be reached. Setup, updates and recovery must work without them.
- No Ethernet is fitted. A W5500 could be added on spare pins later (to be agreed). LAN8720 cannot: its fixed pins collide with the relays and DMX.

Use `partitions_4mb.csv` (two 1.75 MB app slots).

## 6. Architecture

Design this in Stage 1 so later stages add to it instead of rewriting it.

- **Hardware description at run time.** One structure holds relay count, relay drivers and pins, polarity, DMX ports and the modes their wiring allows, status LED, Ethernet and pin claims. Stage 1 fills it from a compiled board profile. Stage 2 loads it from storage. Code outside the board layer must not use pin macros.
- **Relay driver interface.** `init (all off)`, `write(state mask)`, `health`. GPIO now; I2C and shift-register drivers later.
- **Relay engine**, a separate component with no hardware calls, so it can be host-tested: channel values in, relay states out.
- **Destinations.** DMX output ports and relay universes both receive from the merge engine. A relay universe has an Art-Net Port-Address, an sACN universe, protocol and merge settings.
- **Patch.** By default relays take consecutive channels from one start address. The data model must also allow any relay to take its own universe and channel (used in Stage 4). Support up to 4 relay universes.
- **Resource registry.** Every driver and plugin claims its pins and buses; conflicts are refused with a clear message.

## 7. Stage 0 and Stage 1: the owner's unit

### Stage 0: baseline

Copy the repository, run the host tests, build the existing boards, and record results and image sizes before changing anything. Then rename, add `relay8-pico`, and add it to CI. Keep `esp32-devkitc` building as a second classic-ESP32 target.

### Stage 1: relay node

**Control**
- Sources: wired DMX, Art-Net, sACN. Selectable: wired only, network only, or both.
- Default: both, merged highest-takes-precedence by the existing merge engine, sACN priority honoured. (Assumption: confirm with the owner.)
- ArtSync and sACN sync latch relay changes as they do DMX output.

**Switching** (proposed defaults, adjustable per relay in the web page)
- On at value 128 or higher; off at 118 or lower; in between, stay.
- At least 100 ms between changes. A change requested during that time is applied when it ends, using the latest value.
- Optional delay between relays switching on together, to limit supply surge. Default 0.
- With no minimum-time hold, a relay changes within 50 ms of new data.

**Safety behaviour**
- All relays off at power-on, reset, crash, safe mode, factory reset and firmware update.
- They stay off until valid data arrives. Loss actions do not apply before then.
- On loss of all sources, each relay does its own action: off (default), stay, or on.
- Saving settings must not make unaffected relays flicker.
- Web test buttons require sign-in, release by themselves after 30 s, and there is an "all off" button.

**RDM**
- Responder with one personality whose footprint equals the relay count (8), power-control product category.
- Discovery, device info, labels, start address (1 to 505 for 8 relays) and identify. Check what `esp_dmx` already answers.
- RDM and the web page show and change the same start address, and it survives a restart.
- Identify blinks the status LED and never switches relays.

**Web page**
Live relay states and values, source status, patch and switching settings, loss actions, test buttons, network setup, update. Hide controls that this board cannot use.

**Status LED**
Distinct patterns for starting, setup needed, no data, receiving, signal lost, identify, fault and safe mode.

**Recovery**
Keep the boot-loop guard (relays off in safe mode). Propose to the owner a factory reset that needs no button, and wait for the answer before building it.

**Done when**
- Host tests cover thresholds, minimum time, loss actions, boot state, patch limits and settings sanitising.
- All existing tests, fuzzers and board builds pass.
- The owner has a bench checklist covering: boot clicks; relay order; wired desk control; RDM discovery, addressing and identify; Art-Net and sACN; each loss action; update over the web; a 24-hour run with all relays on, recording lowest free memory.

## 8. Stage 2: set up any board in the web page

- One firmware image per chip family: `esp32` and `esp32s3`, 4 MB layout, no PSRAM required. The update check compares chip family instead of board name.
- Settings: module type, relay count 1 to 16, pin per relay, active level, DMX port count (0 allowed), DMX pins (direction pin optional for automatic-direction transceivers, stating what stops working), status LED.
- Presets, plus import and export of the hardware file.
- Pin checks, verified against Espressif datasheets for each module variant:
  - ESP32: flash pins differ between WROOM (6 to 11) and PICO-D4 (6, 7, 8, 11, 16, 17); 34 to 39 are input only; 0, 2, 5, 12, 15 are straps (warn); 1 and 3 are console.
  - ESP32-S3: 26 to 32 are flash/PSRAM, plus 33 to 37 on octal modules; 19 and 20 are USB; 0, 3, 45, 46 are straps (warn); 43 and 44 are UART0.
  - Allow for USB-console boards.
- A new board starts with **no** relay pins driven until hardware settings are confirmed.
- A bad hardware setting must not lock the owner out: after repeated failed starts, boot with all peripherals off and the setup page reachable.

## 9. Stage 3: Ethernet, expanders, ready-made boards

- Ethernet chosen in the web page: none, W5500 (SPI, any suitable pins), LAN8720 (classic ESP32 only; the S3 has no Ethernet MAC). RMII data pins are fixed (19, 21, 22, 25, 26, 27). Reference clock options depend on the module; PICO-D4 cannot use 16 or 17.
- Relay drivers: PCF8574, TCA9554/PCA9554, 74HC595. Confirm each stays off through power-up and reset; report bus faults and retry.
- Check image size and IRAM with both Ethernet drivers built in.

Candidate presets. Pins come from community ESPHome pages, **not** tested or checked against vendor schematics. Verify per hardware revision.

| Board | Reported settings |
|---|---|
| KinCony KC868-A8 (ESP32) | PCF8574 relays at 0x24, active low; SDA 4, SCL 5; LAN8720 MDC 23, MDIO 18, clock out on 17, PHY address 0; RS-485 pins not confirmed. Source: https://devices.esphome.io/devices/KinCony-KC868-A8 |
| Waveshare ESP32-S3-ETH-8DI-8RO | TCA9554 relays at 0x20, active high; SDA 42, SCL 41; W5500 SCK 15, MOSI 13, MISO 14, CS 16, INT 12; RS-485 TX 17, RX 18, no direction pin listed (RDM may not work); WS2812 38; inputs 4 to 11. Source: https://devices.esphome.io/devices/waveshare-esp32-s3-eth-8di-8ro/ |

Ask the owner which boards he actually has before writing presets.

## 10. Stage 4: plugins and sensor nodes

**Plugin system**
- Each plugin is a component with its own switch, registering: name, settings description, pins and buses claimed, start and stop, and the values it produces or consumes.
- The web page builds settings forms from that description, so a new plugin needs no web page edits.
- Three kinds: input (hardware to channel values), output (channel values to hardware), publisher (values to another protocol).
- A crashing or stalled plugin must not stop relay control. Plugins do not run in the DMX tasks.
- Write `docs/PLUGINS.md` and a template plugin.

**Sensor node**: the same firmware with no relays and an input plugin.
- Sends readings as channel values over Art-Net or sACN (unicast option for Wi-Fi), or as wired DMX into a relay unit, selectable in the web page.
- On a cable the sensor node is the only sender, so no desk shares that cable. It needs hardware wired for DMX output.
- "Switch relays directly" needs no rules engine: patch a relay to the sensor's universe and channel and use its switching settings. Give sensors their own universe so they do not fight the desk. Loss actions apply if the sensor goes quiet.
- Relay units can also use local input plugins the same way.

**Outputs**: live values on the web page; the desk reads the Art-Net or sACN channels; publishers for OSC, MQTT and HTTP. Ask the owner which software he uses and build that publisher first.

**Prove it** with one digital input plugin (button or motion sensor, debounced) switching a relay on another unit, over network and over cable. If analogue inputs are added on classic ESP32, avoid ADC2 pins while Wi-Fi is in use.

## 11. Questions for the owner

Ask each before the work that depends on it.

1. Does he have or plan to get an ESTA manufacturer ID?
2. When wired DMX and network both arrive: highest wins (proposed), or wired takes priority?
3. Are the switching defaults in Stage 1 right for the loads?
4. How should factory reset work without a button?
5. Relay board check: is it active low, and is the header order GND, IN1 to IN8, VCC?
6. Stage 3: which ready-made boards?
7. Stage 4: which show software and which sensors?

## 12. Out of scope unless the owner asks

Network-to-DMX and DMX-to-network as relay-unit features (leave Ghostlight's existing port modes working on boards wired for them), ESP-NOW, sensors over RDM, on-device scripting, rule builder, interlocked or timed relay modes.

## Added after the brief

- 29 November 2026, the owner: when done, Ghost Relay goes on the DefeatedWarrior GitHub page, with a browser flasher and a configurator.
- 29 November 2026, the owner's answers to section 11 and the Stage 0 report:
  1. No ESTA manufacturer ID. Keep the prototype ID (`0x7FF0`) for now.
  2. Wired DMX and network together: make it a setting (highest wins, or one side first).
  3. Switching levels and timing: make them settings (the Stage 1 numbers are the defaults).
  4. Factory reset without a button: yes to the power-cycle reset (5 short power-ups).
  5. The relay board is active low.
  6. Drop Ghostlight's own boards (`esp-node-2rdm`, `ghostlight-rev1`); keep both DevKitCs.
  7. Ghostlight is the owner's own project, so the README's "not affiliated or endorsed" line does not apply.
  8. Configurator: yes. A page on the DefeatedWarrior GitHub site that builds the hardware and settings file, imports and exports it, and sends it over USB as the flasher does. After Stage 2; the flasher can follow Stage 1.
