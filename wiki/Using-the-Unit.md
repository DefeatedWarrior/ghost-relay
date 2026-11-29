# Using the Unit

Open the unit's address in a browser (or `http://<name>.local/`). Sign in
as `admin` with the page password, unless sign-in is off. The page has five
parts, and works on a phone too.

![The web page on a phone](images/web-phone.jpg)

## DMX address

| Setting | What it does |
|---|---|
| Art-Net universe (Port-Address) | 0 to 32767; the hint shows Net, Sub-Net and Universe |
| sACN universe | 1 to 63999 |
| Start address | The address of relay 1; the others follow on. The hint shows the range the relays use |
| Follow | Wired DMX and the network, network only, or wired DMX only |
| Network protocol | Art-Net and sACN, Art-Net only, or sACN only |

## Relays

![The relays: name, address, level, state and test buttons](images/web-relays.jpg)

Each relay shows its address, the level it receives and its state, with why
it is in that state (DMX, DMX lost, test, all off, no data).

- **Name**: shown on the page, saved with **Save names**.
- **Test**: holds one relay on or off for 30 seconds, then it follows DMX again.
- **All off (30 s)**: every relay off for 30 seconds; **Release all off** ends it early.

### Switching settings

![Switching settings with the defaults](images/web-switching.jpg)

| Setting | Default | What it does |
|---|---|---|
| On at | 128 | The relay switches on at or above this level |
| Off at | 118 | The relay switches off at or below this level; in between it stays as it is |
| Hold at least (ms) | 100 | The shortest time a relay stays on or off, so a flickering level can't chatter it |
| When DMX is lost | Switch off | Switch off, stay as it is, or switch on |
| Switch-on delay between relays (ms) | 0 | Staggers relays switching on together, to spread inrush current |
| Merge | HTP | How two sources of the same kind combine: highest wins, or latest wins |
| Wired DMX against the network | Merged (highest wins) | Or wired DMX wins, or the network wins |
| Source lost after (s) | 10 | How long a source may stay silent before it counts as gone |
| Patch | Consecutive | Or give each relay its own address |

More on merging, timeouts and loss: [DMX and Network](DMX-and-Network.md).

## DMX port

Off, DMX input, or RDM responder (the default). The port only listens; as an
RDM responder a controller on the line can also find the unit, identify it
and set its start address.

## Network

- **Connect using**: Automatic (Wi-Fi, else the unit's own access point),
  Wi-Fi only, or own access point only.
- **Unit name**: the Art-Net short name, up to 17 characters.
- **Wi-Fi networks**: up to five saved networks; **Scan** lists the ones in
  range (2.4 GHz only).
- **Own access point**: name, password and channel; it can stay on next to
  Wi-Fi, and can open the page when a phone joins.
- **Consoles may change the IP address (ArtIpProg)**.

## System

- **Firmware update**: see [Updating](Updating.md).
- **Sign-in**: change the page password, or turn sign-in off.
- **Status LED brightness**: 0 to 100 %. Identify always lights at full brightness.
- **Restart**, **Download log**, **Factory reset**.
