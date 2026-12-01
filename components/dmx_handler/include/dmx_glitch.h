/*
 * Glitch filter for wired DMX input.
 *
 * DMX has no checksum: noise on a badly terminated line can change a level
 * in one frame and still frame correctly, and one frame is enough to click
 * a relay. A slot follows the line once its level has been steady (each
 * frame within DMX_GLITCH_STEP of the one before) for DMX_GLITCH_FRAMES
 * frames in a row, so:
 *   - a level that jumps and stays is taken on its DMX_GLITCH_FRAMES-th
 *     frame, two frames late (about 46 ms at 44 frames a second),
 *   - a fade, which moves a few steps a frame, is followed without delay,
 *   - a jump that lasts one frame is never taken (and is counted).
 * docs/DESIGN.md, "Wired DMX glitch filter".
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>

#define DMX_GLITCH_SLOTS  512
#define DMX_GLITCH_FRAMES 3     /**< frames a jump must last to be taken */
#define DMX_GLITCH_STEP   32    /**< larger frame-to-frame changes are jumps */

typedef struct {
    uint8_t prev[DMX_GLITCH_SLOTS];     /**< each slot in the last frame */
    uint8_t steady[DMX_GLITCH_SLOTS];   /**< frames in a row, this one included,
                                             each near the one before */
    bool started;                       /**< prev holds a frame */
} dmx_glitch_t;

/** Forget the signal: the next frame starts again (after a signal loss) */
void dmx_glitch_reset(dmx_glitch_t *g);

/**
 * Filter one frame. @p raw holds @p slots levels (slot 1 first); @p out holds
 * the levels passed on so far and is updated in place for those slots only.
 * Returns how many slots this frame showed a one-frame glitch: a level that
 * jumped in the last frame and jumped back in this one, never taken.
 */
uint16_t dmx_glitch_filter(dmx_glitch_t *g, const uint8_t *raw, uint16_t slots, uint8_t *out);
