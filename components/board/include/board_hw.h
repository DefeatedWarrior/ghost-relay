/**
 * @file board_hw.h
 * @brief The hardware description the firmware runs on, and the pin registry
 *
 * Everything that depends on the board is read from board_hw(): DMX ports,
 * output driver groups, LEDs, button, Ethernet, reserved pins. In Stage 1 the
 * struct is filled from the board header (board.h); Stage 2 fills it from a
 * hardware file set up in the web page, so nothing outside components/board
 * may use the BOARD_* pin macros.
 *
 * Outputs are groups of channels, each group run by one output driver
 * (components/outputs). A relay board is one group of switch channels on the
 * GPIO driver; analogue outputs or an expander are other groups.
 * docs/DESIGN.md has the model.
 */
#ifndef BOARD_HW_H
#define BOARD_HW_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "board.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BOARD_OUTPUTS_MAX        16   /* output channels on one node */
#define BOARD_OUTPUT_GROUPS_MAX   4   /* output driver groups */
#define BOARD_GPIO_MAX           49   /* GPIO 0..48 (ESP32-S3) */

typedef struct {
    int8_t uart, tx, rx, dir, bias, led;
    uint8_t modes;            /**< BOARD_MODE_BIT() of every mode the port may run */
    uint8_t default_mode;     /**< dmx_mode_t */
    uint8_t default_send_to;  /**< send_to_t */
} board_dmx_port_t;

typedef struct {
    uint8_t driver;           /**< BOARD_RELAY_* driver id (output_driver.h) */
    uint8_t count;            /**< channels in the group */
    bool active_low;          /**< GPIO drivers: low = on */
    int8_t pin[BOARD_OUTPUTS_MAX];
} board_output_group_t;

typedef struct {
    const char *name;
    const char *id;
    uint8_t dmx_port_count;
    board_dmx_port_t dmx[BOARD_DMX_PORTS];
    uint8_t output_group_count;
    board_output_group_t output[BOARD_OUTPUT_GROUPS_MAX];
    int8_t status_led;
    int8_t reset_button;
    struct {
        bool fitted;
        int8_t spi_host, sck, mosi, miso, cs, irq, rst;
        uint8_t spi_mhz;
    } eth;
    uint64_t reserved;        /**< pins nothing may claim (flash, PSRAM, console) */
    uint64_t strap;           /**< boot strapping pins: allowed, logged */
} board_hw_t;

/** The hardware description (never NULL) */
const board_hw_t *board_hw(void);

/** Output channels on the node: every group's count added up */
uint8_t board_output_count(void);

/** True if DMX port @p port (1-based) may run mode @p mode (dmx_mode_t) */
bool board_port_mode_allowed(int port, int mode);

/** True if DMX port @p port may ever send DMX frames (output or RDM controller) */
bool board_port_can_output(int port);

/**
 * Pin registry. Claim @p gpio for @p owner (a name the message shows, kept
 * by pointer: pass a literal). Refused (ESP_ERR_INVALID_STATE) if the pin is
 * reserved, does not exist, or another owner has it; the reason is logged
 * and kept for board_pin_problem(). Claiming a pin twice for the same owner
 * is fine. -1 (not fitted) is always fine. Call from the main task.
 */
esp_err_t board_pin_claim(int gpio, const char *owner);
/** Give back every pin @p owner holds */
void board_pin_release(const char *owner);
/** Owner of @p gpio, or NULL */
const char *board_pin_owner(int gpio);
/** The last refused claim as a sentence, or NULL if none was refused */
const char *board_pin_problem(void);
/** Forget every claim (host tests) */
void board_pin_reset(void);

#ifdef __cplusplus
}
#endif

#endif /* BOARD_HW_H */
