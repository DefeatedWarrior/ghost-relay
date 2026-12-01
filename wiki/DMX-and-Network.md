# DMX and Network

## One universe

The unit follows one universe. Art-Net (on its Port-Address), sACN (on its
universe) and the wired DMX port all feed it, and the relays read their
addresses from the result. Ghost Relay never sends DMX and never re-sends
data to the network.

## How sources combine

![How sources merge into the relays](images/signal-flow.svg)

- **Several network sources** (two consoles, or two programs on the same
  computer) merge **HTP** by default: for each address the highest level
  wins. LTP (latest wins) is the other choice. Art-Net senders are told apart
  by address, UDP port and Art-Net Physical port, so two programs on one
  computer are two sources.
- **sACN priority** is honoured: a higher-priority sACN source takes over
  from lower ones.
- **Wired DMX against the network**: merged (highest wins), wired DMX wins,
  or the network wins.
- **Protocol**: Art-Net and sACN, Art-Net only, or sACN only.

## Noise on wired DMX

DMX has no checksum, so noise on the line (no terminator at the end of the
line, a long or poor cable, mains wiring alongside) can change a level for
one frame. Ghost Relay only takes a jump in a wired level once it has lasted
three frames, about 46 ms, so a one-frame glitch can't click a relay. A fade
is followed without delay. The log line every 30 s counts the glitches kept
out: if it keeps rising, fix the line (terminate the last device with
120 Ω across A and B).

Every relay switch is logged with the level and which source sent it, for
example `Relay 3 on: level 200 at address 3 (DMX in 200, Art-Net 10.2.70.58 0)`.

## When a source stops

- A network source is **lost after 10 s** of silence by default ("Source
  lost after" in the switching settings, 1 to 60 s). Art-Net senders repeat
  unchanged levels only about once a second, and Wi-Fi drops packets, so a
  short timeout drops sources that are still there.
- **sACN** sources go after 2.5 s at most, as E1.31 requires.
- **Wired DMX** uses the same "Source lost after" time as Art-Net.
- While another source is still live, the relays simply follow it.
- When **every** source is gone, each relay does its **When DMX is lost**
  action: switch off (the default), stay as it is, or switch on. The status
  LED blinks amber.

## Art-Net

- Answers ArtPoll with the unit's name, its one output port and its state.
- ArtAddress can set the names, the universe, the merge mode, the
  protocol, cancel a merge, the LED (normal, mute, locate) and the loss
  action of the relays (hold, zero, full).
- ArtIpProg is allowed unless switched off on the Network part of the page.
- ESTA manufacturer code `0x7FF0` (the prototype range).

## RDM responder

With the port set to RDM responder, a controller on the line can:

- discover the unit (one device, its footprint = the number of relays,
  product category power control),
- read its device information,
- **identify** it: the status LED flashes white at full brightness,
- **set its start address**; the new address is saved within a few seconds.

The RDM manufacturer ID is `0x7FF0`, ESTA's prototype range.
