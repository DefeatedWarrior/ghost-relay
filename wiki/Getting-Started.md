# Getting Started

## What you need

- A supported board. Releases cover `relay8-pico`: an ESP32-PICO-KIT V4.1
  on an 8-channel relay board with a MAX485 module (see [Wiring](Wiring.md)).
- A USB cable that carries data, and Chrome or Edge on a desktop or laptop.
- A 2.4 GHz Wi-Fi network for the unit, or use its own access point.

## 1. Install

1. Open the [flasher](https://defeatedwarrior.github.io/flasher.html#ghost-relay)
   and pick **Ghost Relay**.
2. Choose your board, plug the ESP32 board in over USB and click **Install**.
3. Pick the board's port and confirm. It takes a minute or two.

Installing erases the board: every setting goes. To update a unit that
already runs Ghost Relay and keep its settings, see [Updating](Updating.md).

If no port shows up, your computer may need the CP210x USB driver (the
ESP32-PICO-KIT uses a CP2102N).

## 2. Set it up

Either way works:

- **Over USB** (no Wi-Fi joining needed): stay on the flasher, open
  **Set up over USB**, click **Connect** and pick the port. Set the name,
  the admin password, the Wi-Fi network, the unit's own network password,
  the DMX address and the DMX port mode, then **Save to the unit**. The page
  follows the unit until it is on the network and links to its web page.
- **Over Wi-Fi**: join the unit's own network, `GhostRelay-` and four
  letters and digits, password `12345678`, and open
  [http://192.168.4.1](http://192.168.4.1). A first-run box asks for a page
  password (user `admin`) and a new password for the unit's network (or
  none, for an open network).

![The first-run setup box on the unit's web page](images/web-setup.jpg)

Until that first setup is done the status LED blinks purple slowly.

## 3. Set the address and test the relays

On the unit's web page:

![The DMX address part of the web page](images/web-address.jpg)

1. **DMX address**: the Art-Net universe (Port-Address), the sACN universe
   and the **start address**. Relay 1 follows the start address, relay 2 the
   next one, and so on. Save.
2. **Relays**: give each one a name, and use **Test** to switch one on or off
   for 30 seconds. **All off (30 s)** switches every relay off.
3. Bring up a channel on your console: the relay switches on at level 128
   and off at 118 or below (the defaults; see [Using the Unit](Using-the-Unit.md)).

Default address: Art-Net universe 0 (0:0:0), sACN universe 1, start address
1, following both wired DMX and the network.
