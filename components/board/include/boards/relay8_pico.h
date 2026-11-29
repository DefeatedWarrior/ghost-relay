/*
 * relay8-pico: Will's 8-relay unit. An ESP32-PICO-KIT V4.1 (ESP32-PICO-D4,
 * 4 MB embedded flash, no PSRAM) on the input header of an 8-channel relay
 * board, one MAX485 screw-terminal module and one WS2812B.
 * Settings: boards/relay8-pico/sdkconfig.defaults
 *
 * NOTHING HERE HAS BEEN BUILT OR TESTED ON HARDWARE YET.
 *
 *   DMX port 1   UART1  TX 25 (DI)  RX 26 (RO)  DIR 27 (DE + /RE, high = transmit)
 *                RO through 1.2 kohm, 2.2 kohm from GPIO26 to GND (5 V module);
 *                680 ohm from GPIO27 to GND keeps the driver off at reset
 *   Relays 1-8   GPIO 9, 10, 5, 18, 23, 19, 22, 21 (IN1..IN8), active low
 *                (Will, 29 November 2026). Relay board VCC to 3V3, JD-VCC to
 *                5 V, jumper removed. A relay is off while its pin is high or
 *                not driven, so it stays off through reset and boot.
 *   Status LED   WS2812B DIN on GPIO33 (about 330 ohm in series)
 *   BOOT button  GPIO0 on the PICO-KIT: hold 10 s to factory reset. Not
 *                reachable in the finished case.
 *   Console      UART0, GPIO1 / GPIO3, on the kit's CP2102N
 *   No Ethernet.
 *
 * Pin notes (ESP32-PICO-KIT user guide, Espressif):
 *   - The PICO-D4's embedded flash uses GPIO 6, 7, 8, 11, 16 and 17, not the
 *     WROOM's 6-11. GPIO 9 and 10 are free (header IO9 / IO10) but are
 *     UART1's IO_MUX pins: the DMX port sets its own pins, so UART1 never
 *     claims them. Do not copy esp32-devkitc's pins (16 / 17).
 *   - GPIO12 (MTDI) must be low at power-on: the embedded flash is 3.3 V.
 *   - GPIO5 is a strapping pin and may pulse at boot (relay 3).
 *   - GPIO33 is also the 32 kHz crystal pin: keep the external 32 kHz
 *     crystal option off (the default).
 *
 * The DMX in and out XLRs are wired in parallel (passive thru): this port
 * must never send DMX frames. BOARD_DMX_MODES allows it disabled, DMX input
 * and RDM responder only; the settings, the DMX tester and the DMX tools
 * keep to that (config_sanitize(), dmx_tools). The driver still transmits
 * RDM responses, which is what a responder on a thru line does.
 */
#pragma once

#define BOARD_NAME              "Ghost Relay 8 (ESP32-PICO-KIT)"
#define BOARD_ID                "relay8-pico"   /* tools/build.sh name; firmware uploads must match */
#define BOARD_DMX_PORTS         1

/*                               port 1 */
#define BOARD_DMX_UART          { 1  }
#define BOARD_DMX_TX_GPIO       { 25 }
#define BOARD_DMX_RX_GPIO       { 26 }
#define BOARD_DMX_DIR_GPIO      { 27 }   /* high = transmit */

/* No W5500: no BOARD_ETH_* pins (Kconfig does not select BOARD_HAS_W5500) */

/* Never sends DMX frames (passive thru): disabled, DMX input, RDM responder.
 * Starts as an RDM responder that sends nothing to the network. */
#define BOARD_DMX_MODES         { BOARD_MODES_RECEIVE }
#define BOARD_DMX_DEFAULT_MODE  { BOARD_MODE_RDM_RESPONDER }
#define BOARD_DMX_DEFAULT_SEND_TO { BOARD_SEND_TO_NONE }

#define BOARD_RELAY_DRIVER      BOARD_RELAY_GPIO
#define BOARD_RELAY_COUNT       8
#define BOARD_RELAY_GPIO_LIST   { 9, 10, 5, 18, 23, 19, 22, 21 }
#define BOARD_RELAY_ACTIVE_LOW  1

#define BOARD_STATUS_LED_GPIO   33
#define BOARD_RESET_BUTTON_GPIO 0       /* BOOT */

/* PICO-D4 embedded flash 6, 7, 8, 11, 16, 17; console 1, 3 */
#define BOARD_RESERVED_PINS     (BOARD_PIN(1) | BOARD_PIN(3) | BOARD_PIN(6) | BOARD_PIN(7) | \
                                 BOARD_PIN(8) | BOARD_PIN(11) | BOARD_PIN(16) | BOARD_PIN(17))
/* Strapping pins in use: GPIO0 (button), GPIO5 (relay 3). GPIO12 is left
 * free: it must be low at power-on (3.3 V flash). */
#define BOARD_STRAP_PINS        (BOARD_PIN(0) | BOARD_PIN(2) | BOARD_PIN(5) | BOARD_PIN(12) | BOARD_PIN(15))
