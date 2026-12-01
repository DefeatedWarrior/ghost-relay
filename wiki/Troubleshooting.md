# Troubleshooting

## Installing and USB

| Symptom | Check |
|---|---|
| No port in the browser's list | Use a data cable; install the CP210x driver; use Chrome or Edge on a desktop |
| "Can't open the port" | Close the install window, other flasher tabs and any serial monitor |
| USB setup says "No answer" | The board must run Ghost Relay; open the serial log on the page to see what arrives |

## Network

| Symptom | Check |
|---|---|
| Can't find the unit | Its own network `GhostRelay-XXXX` is up while it can't join Wi-Fi; or use USB setup to see its address |
| Won't join Wi-Fi | 2.4 GHz only; WPA2/WPA3 personal (not enterprise); check the password over USB setup |
| Console doesn't list it | Same subnet as the console; Art-Net on UDP 6454 must not be blocked |

## Relays

| Symptom | Check |
|---|---|
| Relay never switches | Address: relay 1 is the start address; level must reach "On at" (128 by default) |
| Relay flickers or chatters | Raise "Hold at least"; widen the gap between "On at" and "Off at" |
| A relay clicks now and then by itself | Download the log: each switch says the level and which source sent it. A source you don't know (an Art-Net address): set **Follow** to wired DMX only, or move off universe 0. "Glitches kept out" rising: terminate the DMX line (120 Ω at the last device) |
| Relays switch the wrong way round | The board must be active low (IN low = on) as on `relay8-pico` |
| All relays drop for a moment with two consoles | A source went quiet past "Source lost after" (10 s by default); check the network |
| Relays click at power-up | Check JD-VCC / VCC wiring and that the jumper is removed ([Wiring](Wiring.md)) |
| Red slow blink, relays off | Safe mode ([Reset and Recovery](Reset-and-Recovery.md)) |

## DMX and RDM

| Symptom | Check |
|---|---|
| No wired DMX | Port mode must be DMX input or RDM responder; check A/B polarity; "Follow" must include wired DMX |
| RDM controller can't find it | Port mode RDM responder; the controller must be on the same line |

Still stuck? Open an [issue](https://github.com/DefeatedWarrior/ghost-relay/issues)
with the log from System → **Download log**.
