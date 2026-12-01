/* Glitch filter for wired DMX input: see dmx_glitch.h */
#include <string.h>
#include "dmx_glitch.h"

void dmx_glitch_reset(dmx_glitch_t *g)
{
    memset(g, 0, sizeof(*g));
}

static inline uint8_t diff(uint8_t a, uint8_t b)
{
    return a > b ? (uint8_t)(a - b) : (uint8_t)(b - a);
}

uint16_t dmx_glitch_filter(dmx_glitch_t *g, const uint8_t *raw, uint16_t slots, uint8_t *out)
{
    if (slots > DMX_GLITCH_SLOTS) slots = DMX_GLITCH_SLOTS;
    uint16_t glitches = 0;
    for (uint16_t i = 0; i < slots; i++) {
        uint8_t v = raw[i];
        /* steady: frames in a row, this one included, each within
         * DMX_GLITCH_STEP of the one before. A jump starts it again at 1. */
        if (!g->started) {
            g->steady[i] = 1;               /* the first frame: nothing to compare */
        } else if (diff(v, g->prev[i]) <= DMX_GLITCH_STEP) {
            if (g->steady[i] < DMX_GLITCH_FRAMES) g->steady[i]++;
        } else {
            /* A jump back near what was passed on, one frame after a jump
             * away from it that was never taken: that frame was a glitch */
            if (g->steady[i] == 1 && diff(g->prev[i], out[i]) > DMX_GLITCH_STEP &&
                diff(v, out[i]) <= DMX_GLITCH_STEP) {
                glitches++;
            }
            g->steady[i] = 1;
        }
        g->prev[i] = v;
        if (g->steady[i] >= DMX_GLITCH_FRAMES) out[i] = v;
    }
    g->started = true;
    return glitches;
}
