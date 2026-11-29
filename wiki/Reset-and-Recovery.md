# Reset and Recovery

## Factory reset

Any of these puts every setting back to the defaults (name, Wi-Fi, address,
relays, passwords). The relays stay off throughout.

- **Web page**: System → **Factory reset**.
- **Five quick power-ups**: power the unit up five times in a row, each time
  for less than 3 seconds. From the second one the LED blinks orange. Only a
  real power cut counts: a crash or a sagging supply that resets the chip
  doesn't.
- **BOOT button** on the ESP32-PICO-KIT: hold it for 10 seconds (the LED
  blinks red after 3). Usually not reachable once the unit is in its case.

## Lost the password or the address

Use **Set up over USB** on the
[flasher](https://defeatedwarrior.github.io/flasher.html#ghost-relay-setup).
It needs no password: it shows the unit's address and lets you set a new
admin password, Wi-Fi network and access point password. Settings you don't
touch stay as they are.

## Safe mode

If the unit crashes three times in a row, each time within a minute of
starting, it starts in safe mode: the network and the web page work, the
relays stay off, and the LED blinks red slowly. The page explains what
happened; click **Start normally** once the cause is fixed. The crash report
is under System (**Download log**).

## Firmware that won't start

A firmware update that fails to start is rolled back to the previous one by
the bootloader. If a unit doesn't start at all, install it again from the
[flasher](https://defeatedwarrior.github.io/flasher.html#ghost-relay) (this
erases the settings).
