/**
 * @file output_driver.h
 * @brief Output drivers: channel values to hardware
 *
 * Each group of outputs in the hardware description (board_hw.h) is run by
 * one driver. Adding hardware (analogue / PWM outputs, an I2C expander, a
 * DAC) is a new driver: a const output_driver_t, an id in board.h
 * (BOARD_RELAY_*), and an entry in output_drivers.c. Nothing else changes:
 * the output engine, patch, web page and RDM work on channels, not drivers.
 *
 * Rules every driver keeps (docs/DESIGN.md, "Output drivers"):
 *  - init() claims its pins and buses (board_pin_claim()) and puts every
 *    channel in its off state before it drives anything;
 *  - write() is called from the output task only, never from an interrupt;
 *  - safe() puts everything off and may be called from any task, including
 *    the shutdown handler before esp_restart();
 *  - panic_safe(), where the hardware allows it, runs from the panic handler:
 *    IRAM code, register writes only, no locks, no logging.
 */
#ifndef OUTPUT_DRIVER_H
#define OUTPUT_DRIVER_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "board_hw.h"
#include "output_engine.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct output_driver output_driver_t;

/* One running group: the driver, the group's hardware and its own state */
typedef struct {
    const output_driver_t *drv;
    const board_output_group_t *hw;
    uint8_t first;              /* node channel number of the group's channel 0 */
    void *state;                /* the driver's */
    bool ok;
    char problem[64];           /* why it is not ok */
} output_group_t;

struct output_driver {
    const char *name;           /* "gpio", "ledc", ... (logs, web page) */
    uint8_t id;                 /* BOARD_RELAY_* */
    uint8_t kinds;              /* bit per output_kind_t its channels can be */
    esp_err_t (*init)(output_group_t *g);
    /* values[i] for channel i of the group: switch 0/1, level 0-65535 */
    esp_err_t (*write)(output_group_t *g, const uint16_t *values);
    void (*safe)(output_group_t *g);
    void (*panic_safe)(output_group_t *g);   /* NULL if the hardware can't */
    bool (*health)(output_group_t *g);       /* NULL: always healthy */
};

#define OUTPUT_KIND_BIT(k) (1u << (k))

/** The driver with board id @p id, or NULL if this firmware has none */
const output_driver_t *output_driver_find(uint8_t id);

/* ---- The node's outputs (output_drivers.c) ----------------------------- */

/** Start every output group in board_hw(): all channels off. Logs and keeps
 *  going past a group that fails (its channels stay off). */
esp_err_t outputs_init(void);
/** Channels on the node */
uint8_t outputs_count(void);
/** Channel kinds channel @p ch (0-based) can be (OUTPUT_KIND_BIT) */
uint8_t outputs_kinds(uint8_t ch);
/** Write every channel (outputs_count() values) */
esp_err_t outputs_write(const uint16_t *values);
/** The last values written */
void outputs_get(uint16_t *values);
/** Everything off now (any task) */
void outputs_safe(void);
/** False if a group failed to start or stopped answering; @p why (may be
 *  NULL) gets the first group's message */
bool outputs_ok(const char **why);
/** Driver name of channel @p ch */
const char *outputs_driver_name(uint8_t ch);

#ifdef __cplusplus
}
#endif

#endif /* OUTPUT_DRIVER_H */
