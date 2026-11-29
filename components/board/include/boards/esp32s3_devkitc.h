/*
 * ESP32-S3 DevKitC-1 (any N8 / N8R8 / N16R8 module) with 2 RS-485
 * transceivers and no Ethernet chip: Wi-Fi only.
 * Settings: boards/esp32s3-devkitc/sdkconfig.defaults
 *
 *   RS-485 transceiver (MAX485, SP3485, ...)   DevKitC-1
 *   port 1  DI  <- GPIO17   RO -> GPIO16   DE + /RE <- GPIO39
 *   port 2  DI  <- GPIO15   RO -> GPIO18   DE + /RE <- GPIO40
 *
 * The RGB LED is on GPIO48 on DevKitC-1 v1.0 and on GPIO38 on v1.1:
 * change BOARD_STATUS_LED_GPIO if yours is a v1.1.
 */
#pragma once

#define BOARD_NAME              "ESP32-S3 DevKitC-1"
#define BOARD_ID                "esp32s3-devkitc"   /* tools/build.sh name; firmware uploads must match */
#define BOARD_DMX_PORTS         2

/*                               port 1  port 2 */
#define BOARD_DMX_UART          { 1,      2  }
#define BOARD_DMX_TX_GPIO       { 17,     15 }
#define BOARD_DMX_RX_GPIO       { 16,     18 }
#define BOARD_DMX_DIR_GPIO      { 39,     40 }   /* high = transmit */

/* No W5500: no BOARD_ETH_* pins (Kconfig does not select BOARD_HAS_W5500) */

#define BOARD_STATUS_LED_GPIO   48               /* v1.1 boards: 38 */
#define BOARD_RESET_BUTTON_GPIO 0                /* BOOT */

/* Module flash 26-32 (octal PSRAM modules also 33-37); USB 19, 20; console 43, 44 */
#define BOARD_RESERVED_PINS     (BOARD_PIN(19) | BOARD_PIN(20) | BOARD_PIN(26) | BOARD_PIN(27) | \
                                 BOARD_PIN(28) | BOARD_PIN(29) | BOARD_PIN(30) | BOARD_PIN(31) | \
                                 BOARD_PIN(32) | BOARD_PIN(33) | BOARD_PIN(34) | BOARD_PIN(35) | \
                                 BOARD_PIN(36) | BOARD_PIN(37) | BOARD_PIN(43) | BOARD_PIN(44))
#define BOARD_STRAP_PINS        (BOARD_PIN(0) | BOARD_PIN(3) | BOARD_PIN(45) | BOARD_PIN(46))
