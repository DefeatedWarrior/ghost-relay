# Status LED

One WS2812B shows the unit's state. The first match in this list wins.

![Status LED colours](images/status-led.svg)

| LED | Meaning |
|---|---|
| White, fast blink, full brightness | Identify (RDM, the web page or Art-Net locate) |
| Off | Muted by an Art-Net console (ArtAddress LED mute) |
| Orange, fast blink | A quick power-up was counted toward a factory reset (see [Reset and Recovery](Reset-and-Recovery.md)) |
| Red, fast blink | A fault: the relays can't be driven, or the network failed |
| Red, slow blink | Safe mode: after repeated crashes the relays stay off until you start normally |
| Purple, slow blink | First-run setup not done yet |
| Green | Receiving DMX |
| Amber, slow blink | DMX was lost; the relays did their loss action |
| Blue, breathing | On the network, no DMX yet |
| Light blue | Starting up |

While the BOOT button is held for a factory reset the LED blinks red fast
after 3 seconds, and goes solid red when the reset happens at 10 seconds.

The brightness is set under System on the web page (0 to 100 %). Identify
ignores it and always lights at full brightness.
