# Ghost Relay

![Ghost Relay: relays that follow Art-Net, sACN and wired DMX](images/hero.svg)

**Relays that follow Art-Net, sACN and wired DMX.** Ghost Relay is firmware
for ESP32 relay boards: each relay sits on one DMX address and switches on
and off with it, so a lighting console can run house lights, smoke machines,
motors or anything on a contactor like a dimmer channel.

> **Version 1.0.1.** Tested on a computer (unit tests and fuzzing); 1.0.0
> passed the bench checks on the 8-relay unit. See [Status and Known Issues](Status-and-Known-Issues.md).

## How it works

![Art-Net, sACN and wired DMX merge into one universe; each relay follows one address](images/signal-flow.svg)

## Where to go

| I want to... | Go to |
|---|---|
| Install it and set it up | [Getting Started](Getting-Started.md) |
| Wire up the 8-relay unit | [Wiring](Wiring.md) |
| Learn the web page | [Using the Unit](Using-the-Unit.md) |
| Understand how sources merge, loss, RDM | [DMX and Network](DMX-and-Network.md) |
| Read the status LED | [Status LED](Status-LED.md) |
| Update the firmware | [Updating](Updating.md) |
| Reset it or get back in | [Reset and Recovery](Reset-and-Recovery.md) |
| Fix a problem | [Troubleshooting](Troubleshooting.md) · [FAQ](FAQ.md) |
| See what comes next | [Roadmap](Roadmap.md) |

## Quick facts

| | |
|---|---|
| Inputs | Art-Net 4, sACN (E1.31), wired DMX512 with RDM responder |
| Relays | 1 to 16 per unit (8 on `relay8-pico`) |
| Chips | ESP32 and ESP32-S3 (releases: `relay8-pico` only so far) |
| Set-up | A web page on the unit, or over USB from the [flasher](https://defeatedwarrior.github.io/flasher.html#ghost-relay) |
| Updates | Upload on the web page, with roll-back if the new firmware doesn't start |
| Licence | MIT. Built on the Ghostlight Node firmware |

Ghost Relay only listens. It never sends DMX or re-sends data to the
network; the one time it transmits on the DMX line is to answer an RDM
controller.
