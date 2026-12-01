# Status and Known Issues

## Status (1.0.1)

| Area | State |
|---|---|
| Builds | Every board builds without warnings |
| Unit tests | 311 host tests and three fuzzers pass |
| Wired DMX glitch filter and switch log (1.0.1) | Host-tested; bench check to do |
| Bench checklist (1.0.0) | Passed on the 8-relay unit: relay safety at power-up, reset, crash and update; roll-back; the factory resets; wired DMX; RDM; loss actions; two Art-Net sources |
| Flasher | Install and USB setup tested against a simulated unit; not part of the bench checklist |
| Other boards | `esp32-devkitc` and `esp32s3-devkitc` build and are host-tested, but have no relays until Stage 2 |

## Known issues and limits

- **RDM manufacturer ID** `0x7FF0` is ESTA's prototype range. Fine for your
  own units; a product needs its own ESTA ID.
- **One universe** per unit, and no DMX output (by design).
- **Wi-Fi only** on `relay8-pico`. Ethernet boards come later.
- **Releases cover `relay8-pico` only.** `esp32-devkitc` and
  `esp32s3-devkitc` build but have no relays yet.
- A lost source now takes **10 s** to count as gone (sACN 2.5 s). Lower
  "Source lost after" if the loss action must start sooner.
