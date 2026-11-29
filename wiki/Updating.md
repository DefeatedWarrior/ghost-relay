# Updating

Updates keep every setting.

1. Download `ghost-relay-<board>-<version>-ota.bin` for your board from the
   [releases](https://github.com/DefeatedWarrior/ghost-relay/releases)
   (or the link on the [flasher](https://defeatedwarrior.github.io/flasher.html#ghost-relay-update)).
2. On the unit's web page open **System**, choose the file under
   **Firmware update** and click **Install**.
3. The relays switch off during the update and the unit restarts.

Use the **OTA** file, not the `-full.bin` one: the full image is for a first
install from the flasher and erases the settings.

The unit refuses an image built for a different board. If the new firmware
doesn't start properly, the unit goes back to the old one on its own.

## Pre-releases

Versions with a `-` in them, such as `1.0.0-beta.1`, are pre-releases:
built and tested on a computer, with bench checks still to do. The flasher
offers the newest release, pre-release or not.
