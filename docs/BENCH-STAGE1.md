# Stage 1 bench checklist: `relay8-pico`

**Result: every check below passed on the first unit with 1.0.0-beta.1
(29 November 2026, reported by the owner), which led to release 1.0.0.**
Run them again on a new unit or after changes to `main/`, the board file or
the relay driver. Do them in order: the early ones protect the board and the
loads.

**Kit:** ESP32-PICO-KIT V4.1 on the relay unit, the 8-relay board (active
low), the DMX transceiver on port 1 (in and out XLRs wired in parallel), a
WS2812B on GPIO33, a USB cable, a DMX console or USB-DMX dongle with RDM (for
example an Enttec DMX USB Pro with RDM software), a laptop on the same
network, and a multimeter.

**Before the first power-up:** no mains loads on the relay contacts. Use the
relay clicks and the board's own relay LEDs, or a multimeter on the contacts.

## 1. Flash and boot

```bash
tools/build.sh relay8-pico
tools/build.sh relay8-pico flash monitor
```

| # | Do | Expect |
|---|---|---|
| 1.1 | Power up with nothing on DMX | No relay clicks at any point, including the moment of power-up and the flash's own reset. The log shows `8 outputs follow the output universe`. |
| 1.2 | Watch the LED from power-up | Light blue (starting), then blue breathing once the network is up (no data). Purple slow blink instead if the first-run setup is not done yet. |
| 1.3 | Read the log | No `pin` errors (no clash on 9, 10, 5, 18, 23, 19, 22, 21, 33, 0). Port 1 starts as `RDM responder`. |
| 1.4 | Measure GPIO12 at power-up | Low (it is left unused, the flash needs it low). |

## 2. Relays follow the data

| # | Do | Expect |
|---|---|---|
| 2.1 | Console on the DMX in, universe 1, channel 1 to 127 | Relay 1 stays off. |
| 2.2 | Channel 1 to 128 | Relay 1 on. The LED goes green (receiving). |
| 2.3 | Channel 1 down to 120, then 117 | Stays on at 120. Off at 117 (off below 118). |
| 2.4 | Flick channel 1 between 0 and 255 as fast as you can | The relay changes at most every 100 ms (hold time) and ends in the last state you set. |
| 2.5 | Channels 1 to 8 one by one | Relays 1 to 8 in order (pins 9, 10, 5, 18, 23, 19, 22, 21). Check the order matches the board's labels. |
| 2.6 | Art-Net universe 0 from a laptop (QLC+ or similar), channels 1 to 8 | Same as wired. With wired and Art-Net both sending, the highest level wins (default precedence). |
| 2.7 | sACN universe 1 | Same as Art-Net. |
| 2.8 | Pull the DMX cable while relays are on | Within a few seconds (wired loss 1 s, then the merge engine's failsafe) every relay goes off (loss "off") and the LED blinks amber (signal lost). Note the time it takes. |
| 2.9 | Set output 1's loss to "stay", repeat 2.8 | Relay 1 stays as it was. |
| 2.10 | Switching settings, "Wired against network": wired first; Art-Net and wired both sending | Wired wins. Pull the cable: Art-Net takes over. |
| 2.12 | Two Art-Net programs on the same laptop, same universe: one holds channel 1 at 255, the other at 0 | Relay 1 stays on, steady (HTP). Stop the first program: off after the source timeout (10 s by default). |
| 2.11 | Art-Net on universe 5 (not the one set) | Relays don't follow; the log says `not routed` at most every 5 s. |
| 2.13 (1.0.1) | Channel 1 to 255, then 0 | Each switch logs a line: `Relay 1 on: level 255 at address 1 (DMX in 255)`, then `Relay 1 off: ...`. |
| 2.14 (1.0.1) | Leave the unterminated line running for an hour with relays off | No clicks. The 30 s line's `glitches kept out` may rise: each one is a click 1.0.0 would have made. Then terminate the last device (120 Ω across A and B) and watch the count stop rising. |
| 2.15 (1.0.1) | A fast cue (snap 0 to full) and a slow fade through 128 | Relay follows the snap within about 50 ms of the console; follows the fade as before. |

## 3. Never transmits on the DMX line

| # | Do | Expect |
|---|---|---|
| 3.1 | Scope or DMX analyser on the line, no RDM controller connected | The unit sends nothing, ever. |
| 3.2 | DMX port section of the page | Mode list shows only Off, DMX input, RDM responder. No send-to, tools or tester anywhere. |
| 3.3 | `POST /api/config` with `port1.mode = 1` (output), then `port1.mode = 3` (RDM controller) | Both refused (400, "This DMX port can be off, a DMX input or an RDM responder"). Nothing sent on the line. |
| 3.4 | Art-Net controller (DMX Workshop or similar) | ArtPollReply shows one output port, the output universe. The unit sends no ArtDmx and no sACN. |

## 4. RDM

| # | Do | Expect |
|---|---|---|
| 4.1 | RDM discovery from the controller | One device, "Ghost Relay 0.1.x" software label, category power control, personality "8 relays", footprint 8, start address 1. |
| 4.2 | Set the DMX start address to 20 from the controller | Within about 1 s the web page shows start 20 and relays follow channels 20 to 27. The setting survives a restart. |
| 4.3 | Set the start address to 510 | Refused (8 channels don't fit): the address goes back to 20. |
| 4.4 | Switching settings: patch "Own address per relay", then try 4.2 again | Refused and put back; the custom patch is unchanged. |
| 4.5 | RDM identify on | The LED blinks white fast. No relay changes. |

## 5. Web page

| # | Do | Expect |
|---|---|---|
| 5.1 | Open the page | One page: DMX address (Art-Net, sACN, start address, follows, protocol) at the top, then the 8 relays (name, address, level, state, On / Off), the DMX port, network and system. "Switching settings" is folded away. |
| 5.2 | Set the start address to 10 and save | The relays table shows addresses 10 to 17 and the relays follow those channels. Still there after a restart. |
| 5.3 | Click On for relay 3 with no data | Relay 3 on for 30 s ("test 29 s" counting down), then back to what the data says. Release ends it early. |
| 5.4 | "All off (30 s)" while the console holds relays on | Every relay off at once (not held by the 100 ms hold time). Back after 30 s, or at once with "Release all off". |
| 5.5 | Change relay 5's on / off levels and save while relays 1 to 4 are on | Relays 1 to 4 don't flicker. |
| 5.6 | Switch-on delay 500 ms, then bring channels 1 to 8 up together | Relays come on one after another, 0.5 s apart, 1 first. |
| 5.7 | Sign out, then `POST /api/outputs/test` with curl | 401: tests need the sign-in. |
| 5.8 | System → Unit, LED brightness slider to 10 %, then 0 %, then 100 % | The LED dims at once, goes off at 0 %, full at 100 %. Survives a restart (the boot colour is already dimmed). At 0 % and 10 %, Identify still blinks white at full brightness. |
| 5.9 | First start after updating from Stage 1 | Address, names and switching settings kept (the settings file is moved to version 3 and saved once: the log says `Config upgraded/repaired, saving`). |

## 6. Power, crashes, updates

| # | Do | Expect |
|---|---|---|
| 6.1 | Relays on, pull the power and plug it back | Relays off through the restart until data arrives again. |
| 6.2 | Relays on, `POST /api/system/restart` | Relays drop before the restart (shutdown handler), no chatter. |
| 6.3 | Relays on, firmware update from the System section with `ghost-relay-relay8-pico-ota.bin` | Every relay goes off as the upload starts (the page shows "firmware update running"). After the restart they follow the data again. Cancel an upload halfway: they follow the data again without a restart. |
| 6.4 | Relays on, force a crash (a debug build with a `abort()` on a web route, or a watchdog) | Relays off at the panic (IRAM panic hook), before the restart. |
| 6.5 | Power up for 1 s and off, 2 times | LED blinks orange fast on the 2nd power-up for the first 3 s. |
| 6.6 | 5 quick power-ups in a row (each under 3 s) | Settings back to factory (node name, Wi-Fi, password), relays off throughout. |
| 6.7 | Power up normally and wait 5 s, then 4 quick power-ups | No reset (the count started again). |
| 6.8 | A supply that sags and resets the chip (brown-out) several times | No reset: only real power-offs count. |

## 7. Measure (for `docs/SIZES.md`)

| # | Do | Expect |
|---|---|---|
| 7.1 | System page, Memory, after 10 minutes with Art-Net, sACN and wired DMX all sending, and the web page open | Free heap and its low-water mark; send them to Claude for `docs/SIZES.md`. Below 20 KB low water is a problem. |
| 7.2 | Relay switching time from DMX change to contact, with a scope on the DMX line and the relay coil | Under 50 ms plus the relay's own time (task wakes on data). |
