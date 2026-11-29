# Status and Known Issues

## Status (1.0.0-beta.1)

| Area | State |
|---|---|
| Builds | Every board builds without warnings |
| Unit tests | 299 host tests and three fuzzers pass |
| On hardware | The first unit runs the stripped-down build and follows Art-Net from two sources |
| Bench checklist | Not run in full yet: relay safety at power-up, reset, crash and update; roll-back; the factory resets; wired DMX; RDM; loss actions |
| Flasher | Install and USB setup tested against a simulated unit, not yet on a real one |

v1.0.0 follows once the bench checklist passes.

## Known issues and limits

- **RDM manufacturer ID** `0x7FF0` is ESTA's prototype range. Fine for your
  own units; a product needs its own ESTA ID.
- **One universe** per unit, and no DMX output (by design).
- **Wi-Fi only** on `relay8-pico`. Ethernet boards come later.
- **Releases cover `relay8-pico` only.** `esp32-devkitc` and
  `esp32s3-devkitc` build but have no relays yet.
- A lost source now takes **10 s** to count as gone (sACN 2.5 s). Lower
  "Source lost after" if the loss action must start sooner.
