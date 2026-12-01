/* Unit tests: components/dmx_handler/dmx_glitch.c (wired DMX glitch filter). */
#include "dmx_glitch.h"
#include <string.h>
#include "test.h"

static dmx_glitch_t g;
static uint8_t out[DMX_GLITCH_SLOTS];

/* One frame where every slot has level @p v; returns slot 1 as passed on */
static uint8_t frame(uint8_t v, uint16_t *glitches)
{
    uint8_t raw[DMX_GLITCH_SLOTS];
    memset(raw, v, sizeof(raw));
    uint16_t n = dmx_glitch_filter(&g, raw, DMX_GLITCH_SLOTS, out);
    if (glitches) *glitches += n;
    return out[0];
}

static void start(uint8_t v)
{
    dmx_glitch_reset(&g);
    memset(out, 0, sizeof(out));
    for (int i = 0; i < DMX_GLITCH_FRAMES; i++) frame(v, NULL);
}

static void test_first_level_taken_on_third_frame(void)
{
    dmx_glitch_reset(&g);
    memset(out, 0, sizeof(out));
    CHECK_EQ(frame(200, NULL), 0);
    CHECK_EQ(frame(200, NULL), 0);
    CHECK_EQ(frame(200, NULL), 200);
    CHECK_EQ(out[511], 200);
}

static void test_one_frame_spike_kept_out(void)
{
    uint16_t glitches = 0;
    start(0);
    CHECK_EQ(frame(255, &glitches), 0);     /* noise: one frame at full */
    CHECK_EQ(frame(0, &glitches), 0);
    CHECK_EQ(frame(0, &glitches), 0);
    CHECK_EQ(frame(0, &glitches), 0);
    CHECK_EQ(glitches, DMX_GLITCH_SLOTS);   /* once for every slot */
}

static void test_one_frame_dropout_kept_out(void)
{
    uint16_t glitches = 0;
    start(255);
    CHECK_EQ(frame(0, &glitches), 255);     /* a relay that is on stays on */
    CHECK_EQ(frame(255, &glitches), 255);
    CHECK_EQ(glitches, DMX_GLITCH_SLOTS);
}

static void test_two_frame_spike_kept_out(void)
{
    uint16_t glitches = 0;
    start(0);
    CHECK_EQ(frame(250, &glitches), 0);
    CHECK_EQ(frame(250, &glitches), 0);
    CHECK_EQ(frame(0, &glitches), 0);
    CHECK_EQ(frame(0, &glitches), 0);
    CHECK_EQ(glitches, 0);                  /* not counted: it lasted two frames */
}

static void test_snap_taken_two_frames_late(void)
{
    uint16_t glitches = 0;
    start(0);
    CHECK_EQ(frame(255, &glitches), 0);
    CHECK_EQ(frame(255, &glitches), 0);
    CHECK_EQ(frame(255, &glitches), 255);
    CHECK_EQ(frame(0, &glitches), 255);     /* and back down the same way */
    CHECK_EQ(frame(0, &glitches), 255);
    CHECK_EQ(frame(0, &glitches), 0);
    CHECK_EQ(glitches, 0);
}

static void test_fade_followed_without_delay(void)
{
    start(0);
    for (int v = 6; v <= 252; v += 6) {     /* a 1.9 s fade at 44 frames a second */
        CHECK_EQ(frame((uint8_t)v, NULL), v);
    }
}

static void test_fast_fade_taken_when_it_slows(void)
{
    start(0);
    /* 40 a frame, faster than DMX_GLITCH_STEP: held, then the end level */
    CHECK_EQ(frame(40, NULL), 0);
    CHECK_EQ(frame(80, NULL), 0);
    CHECK_EQ(frame(120, NULL), 0);
    CHECK_EQ(frame(160, NULL), 0);
    CHECK_EQ(frame(160, NULL), 0);
    CHECK_EQ(frame(160, NULL), 160);
}

static void test_short_frame_leaves_the_rest(void)
{
    start(100);
    uint8_t raw[24];
    memset(raw, 100, sizeof(raw));
    for (int i = 0; i < DMX_GLITCH_FRAMES; i++) dmx_glitch_filter(&g, raw, sizeof(raw), out);
    CHECK_EQ(out[23], 100);
    CHECK_EQ(out[24], 100);                 /* untouched */
    memset(raw, 0, sizeof(raw));
    for (int i = 0; i < DMX_GLITCH_FRAMES; i++) dmx_glitch_filter(&g, raw, sizeof(raw), out);
    CHECK_EQ(out[0], 0);
    CHECK_EQ(out[23], 0);
    CHECK_EQ(out[24], 100);
}

static void test_one_slot_only(void)
{
    start(0);
    uint8_t raw[DMX_GLITCH_SLOTS] = {0};
    raw[2] = 255;                           /* noise on address 3 alone */
    CHECK_EQ(dmx_glitch_filter(&g, raw, DMX_GLITCH_SLOTS, out), 0);
    raw[2] = 0;
    CHECK_EQ(dmx_glitch_filter(&g, raw, DMX_GLITCH_SLOTS, out), 1);
    CHECK_EQ(out[2], 0);
}

int main(void)
{
    RUN(test_first_level_taken_on_third_frame);
    RUN(test_one_frame_spike_kept_out);
    RUN(test_one_frame_dropout_kept_out);
    RUN(test_two_frame_spike_kept_out);
    RUN(test_snap_taken_two_frames_late);
    RUN(test_fade_followed_without_delay);
    RUN(test_fast_fade_taken_when_it_slows);
    RUN(test_short_frame_leaves_the_rest);
    RUN(test_one_slot_only);
    return test_summary();
}
