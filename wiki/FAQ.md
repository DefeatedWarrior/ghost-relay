# FAQ

**Can it send DMX, or act as an Art-Net to DMX node?**
No. Ghost Relay only receives. For a DMX node, see the
[Ghostlight Node](https://defeatedwarrior.github.io/projects/ghostlight-node.html).

**Can I use two consoles at once?**
Yes. Sources merge highest-wins (HTP) by default, or latest-wins (LTP).
See [DMX and Network](DMX-and-Network.md).

**What happens when the console is switched off?**
After 10 seconds without data (sACN: 2.5 s) each relay does its "When DMX
is lost" action: off by default, or stay, or on.

**Can I dim with it?**
No: relays are on or off. A level at or above "On at" switches the relay
on, at or below "Off at" switches it off.

**Does it need a password?**
The first-run setup asks for one; you can choose none, and then anyone on
the network can change settings and switch the relays.

**Which boards does it run on?**
Releases cover `relay8-pico`. Other ESP32 and ESP32-S3 relay boards are the
next stage ([Roadmap](Roadmap.md)).

**Is it safe for mains loads?**
The relay board and its wiring decide that, not the firmware. Use relays
rated for the load, keep mains wiring enclosed, and remember this is a
pre-release.
