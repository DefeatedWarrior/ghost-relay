# Roadmap

| Stage | What it adds | State |
|---|---|---|
| 0 | Baseline from the Ghostlight Node firmware, renamed, `relay8-pico` build | done |
| 1 | Relay output on the 8-relay unit: relays, patch, switching levels, loss actions, RDM responder, web page, status LED, browser flasher | 1.0.0-beta.1; bench checks to do |
| 2 | Any relay board set up in the web page: one image per chip family | next |
| 3 | Ethernet (W5500, LAN8720), I2C and shift-register relay drivers, ready-made boards | later |
| 4 | Plugins and sensor inputs: buttons, sensors, analogue in, analogue outputs | later |

Also planned: a configurator on the
[flasher site](https://defeatedwarrior.github.io/flasher.html) that builds,
imports, exports and sends a unit's hardware and settings file over USB
(after Stage 2).

Inputs and outputs are drivers behind common interfaces, so analogue
outputs and physical inputs plug in next to the relay driver.
