/**
 * @file input_driver.h
 * @brief Input drivers: hardware to channel values (interface; drivers come in Stage 4)
 *
 * The other half of the modular I/O (docs/DESIGN.md, "Input drivers"). An
 * input driver reads hardware (a button, a motion sensor, an analogue input)
 * and writes channel values into the node's local input universe. That
 * universe is a merge source like wired DMX, so outputs can be patched to it,
 * and it can be sent to the network or down a DMX cable (sensor node).
 *
 * Input drivers run in their own task, never in a DMX or network task, and a
 * stalled one never holds up the outputs: the local universe simply goes
 * "lost" and each output channel's loss action applies.
 *
 * Stage 1 defines the interface only, so the output side is built to take
 * local inputs from the start. No input driver is compiled in yet.
 */
#ifndef INPUT_DRIVER_H
#define INPUT_DRIVER_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define INPUT_CHANNELS_MAX 32   /* channels one driver may produce */

typedef struct input_driver input_driver_t;

typedef struct {
    const input_driver_t *drv;
    uint16_t first_address;     /* where its channels go in the local universe (1-512) */
    uint8_t count;
    void *state;
    bool ok;
    char problem[64];
} input_group_t;

struct input_driver {
    const char *name;
    uint8_t id;
    uint16_t period_ms;         /* how often poll() runs */
    esp_err_t (*init)(input_group_t *g);       /* claims pins / buses */
    /* Fill values[0..count-1] (0-255). false = no reading this time. */
    bool (*poll)(input_group_t *g, uint8_t *values);
    void (*stop)(input_group_t *g);
};

#ifdef __cplusplus
}
#endif

#endif /* INPUT_DRIVER_H */
