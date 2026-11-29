/**
 * @file board.h
 * @brief Hardware description of the board the firmware is built for
 *
 * Everything that depends on the PCB lives in one header per board under
 * boards/, picked by the "Ghost Relay > Board" menuconfig choice. The rest of
 * the firmware only uses the BOARD_* names below, never pin numbers.
 *
 * Adding a board: copy one of the headers in boards/, add it to the choice in
 * main/Kconfig.projbuild and to the list below, and add
 * boards/<name>/sdkconfig.defaults at the top of the repository
 * (docs/DEVELOPING.md walks through it).
 *
 * A board header must define:
 *   BOARD_NAME, BOARD_ID (the boards/<name> folder name: web firmware
 *     uploads must carry the same one), BOARD_DMX_PORTS,
 *   BOARD_DMX_UART, BOARD_DMX_TX_GPIO, BOARD_DMX_RX_GPIO, BOARD_DMX_DIR_GPIO
 *     (tables indexed by port - 1; UART numbers are esp_dmx port numbers)
 * and if it has a W5500 (CONFIG_BOARD_HAS_W5500):
 *   BOARD_ETH_SPI_HOST, BOARD_ETH_SCK_GPIO, BOARD_ETH_MOSI_GPIO,
 *   BOARD_ETH_MISO_GPIO, BOARD_ETH_CS_GPIO, BOARD_ETH_INT_GPIO
 * A board without a W5500 leaves all BOARD_ETH_* out and builds Wi-Fi only.
 * Everything else is optional; -1 means "not fitted". The firmware reads all
 * of it through board_hw() (board_hw.h), never these macros.
 */

#ifndef BOARD_H
#define BOARD_H

#include "sdkconfig.h"
#include "soc/soc_caps.h"

#if CONFIG_BOARD_RELAY8_PICO
#include "boards/relay8_pico.h"
#elif CONFIG_BOARD_ESP32_DEVKITC
#include "boards/esp32_devkitc.h"
#elif CONFIG_BOARD_ESP32S3_DEVKITC
#include "boards/esp32s3_devkitc.h"
#else
#error "No board selected: idf.py menuconfig > Ghost Relay > Board (or use tools/build.sh <board>)"
#endif

#if BOARD_DMX_PORTS < 1 || BOARD_DMX_PORTS > 4
#error "BOARD_DMX_PORTS must be 1..4"
#endif

#if !defined(BOARD_ID)
#error "The board header needs a BOARD_ID: its boards/<name> folder name"
#endif

#if CONFIG_BOARD_HAS_W5500 && !defined(BOARD_ETH_CS_GPIO)
#error "The board selects BOARD_HAS_W5500 but its header has no BOARD_ETH_* pins"
#endif
#if !CONFIG_BOARD_HAS_W5500 && defined(BOARD_ETH_CS_GPIO)
#error "The board header has BOARD_ETH_* pins: add select BOARD_HAS_W5500 to its Kconfig entry"
#endif

/* ---- Values the board headers use ------------------------------------- */

/* Bit of one GPIO in BOARD_RESERVED_PINS / BOARD_STRAP_PINS */
#define BOARD_PIN(n)            (1ULL << (n))

/* DMX port modes (same numbers as dmx_mode_t in config_manager.h) */
#define BOARD_MODE_DISABLED      0
#define BOARD_MODE_OUTPUT        1
#define BOARD_MODE_INPUT         2
#define BOARD_MODE_RDM_MASTER    3
#define BOARD_MODE_RDM_RESPONDER 4
#define BOARD_MODE_BIT(m)        (1u << (m))
#define BOARD_MODES_ALL          0x1F
/* Never sends DMX frames: disabled, input, RDM responder */
#define BOARD_MODES_RECEIVE      (BOARD_MODE_BIT(BOARD_MODE_DISABLED) | \
                                  BOARD_MODE_BIT(BOARD_MODE_INPUT) | \
                                  BOARD_MODE_BIT(BOARD_MODE_RDM_RESPONDER))

/* Where an input port sends its DMX (same numbers as send_to_t) */
#define BOARD_SEND_TO_ALL        0
#define BOARD_SEND_TO_NONE       3

/* Output drivers (board_hw.h: board_output_group_t.driver) */
#define BOARD_RELAY_NONE         0
#define BOARD_RELAY_GPIO         1   /* one GPIO per switch channel */

/* ---- Optional fields: defaults ---------------------------------------- */

#if BOARD_DMX_PORTS == 1
#define BOARD_PER_PORT(v)       { v }
#elif BOARD_DMX_PORTS == 2
#define BOARD_PER_PORT(v)       { v, v }
#elif BOARD_DMX_PORTS == 3
#define BOARD_PER_PORT(v)       { v, v, v }
#else
#define BOARD_PER_PORT(v)       { v, v, v, v }
#endif
#define BOARD_NONE_PER_PORT     BOARD_PER_PORT(-1)

/* DMX port modes allowed (BOARD_MODE_BIT of each), default mode, default
 * send-to of an input port */
#ifndef BOARD_DMX_MODES
#define BOARD_DMX_MODES          BOARD_PER_PORT(BOARD_MODES_ALL)
#endif
#ifndef BOARD_DMX_DEFAULT_MODE
#define BOARD_DMX_DEFAULT_MODE   BOARD_PER_PORT(BOARD_MODE_OUTPUT)
#endif
#ifndef BOARD_DMX_DEFAULT_SEND_TO
#define BOARD_DMX_DEFAULT_SEND_TO BOARD_PER_PORT(BOARD_SEND_TO_ALL)
#endif
/* Outputs on GPIO pins (relays). BOARD_RELAY_GPIO_LIST: one pin per channel. */
#ifndef BOARD_RELAY_DRIVER
#define BOARD_RELAY_DRIVER       BOARD_RELAY_NONE
#endif
#ifndef BOARD_RELAY_COUNT
#define BOARD_RELAY_COUNT        0
#endif
#ifndef BOARD_RELAY_GPIO_LIST
#define BOARD_RELAY_GPIO_LIST    { -1 }
#endif
#ifndef BOARD_RELAY_ACTIVE_LOW
#define BOARD_RELAY_ACTIVE_LOW   0
#endif
/* Pins nothing may claim (flash, PSRAM, console) and boot straps (warned) */
#ifndef BOARD_RESERVED_PINS
#define BOARD_RESERVED_PINS      0ULL
#endif
#ifndef BOARD_STRAP_PINS
#define BOARD_STRAP_PINS         0ULL
#endif
#if BOARD_RELAY_COUNT < 0 || BOARD_RELAY_COUNT > 16
#error "BOARD_RELAY_COUNT must be 0..16"
#endif

/* Per-port LED (active high) */
#ifndef BOARD_PORT_LED_GPIO
#define BOARD_PORT_LED_GPIO     BOARD_NONE_PER_PORT
#endif
/* Per-port RS-485 bias switch (active high, low = no bias). The firmware
 * turns it on while the port drives the bus (output / RDM controller). */
#ifndef BOARD_DMX_BIAS_GPIO
#define BOARD_DMX_BIAS_GPIO     BOARD_NONE_PER_PORT
#endif
/* WS2812 status LED */
#ifndef BOARD_STATUS_LED_GPIO
#define BOARD_STATUS_LED_GPIO   -1
#endif
/* Factory-reset button (active low, hold 10 s) */
#ifndef BOARD_RESET_BUTTON_GPIO
#define BOARD_RESET_BUTTON_GPIO -1
#endif
/* W5500 hardware reset (active low) */
#ifndef BOARD_ETH_RST_GPIO
#define BOARD_ETH_RST_GPIO      -1
#endif
#ifndef BOARD_ETH_SPI_MHZ
#define BOARD_ETH_SPI_MHZ       20
#endif

/* ---- CPU cores ---------------------------------------------------------- */

/* DMX tasks get their own core on dual-core chips; the network side
 * (Wi-Fi, lwIP, Art-Net/sACN receive, web server) stays on core 0. */
#if CONFIG_FREERTOS_UNICORE || SOC_CPU_CORES_NUM < 2
#define BOARD_CORE_DMX          0
#else
#define BOARD_CORE_DMX          1
#endif
#define BOARD_CORE_NET          0

#endif /* BOARD_H */
