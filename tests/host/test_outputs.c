/* Output engine and patch (components/outputs/output_engine.c): switching
 * thresholds, minimum time, surge delay, loss actions, boot state, tests,
 * "all off", level channels, patch limits. */
#include <stdlib.h>
#include "output_engine.h"
#include "test.h"

static output_engine_config_t cfg;
static output_engine_t eng;
static output_input_t in[OUTPUT_MAX];
static uint16_t out[OUTPUT_MAX];

static void setup(uint8_t count)
{
    output_engine_defaults(&cfg, count);
    output_engine_init(&eng, &cfg);
    memset(in, 0, sizeof(in));
    memset(out, 0xAA, sizeof(out));
}

static void live(int ch, uint8_t level)
{
    in[ch].data = OUTPUT_DATA_LIVE;
    in[ch].level = level;
}

static void step(uint32_t t)
{
    output_engine_step(&eng, in, t, out);
}

static void test_defaults(void)
{
    output_engine_defaults(&cfg, 8);
    CHECK_EQ(cfg.count, 8);
    CHECK_EQ(cfg.surge_ms, 0);
    CHECK_EQ(cfg.ch[0].kind, OUTPUT_KIND_SWITCH);
    CHECK_EQ(cfg.ch[0].on_level, 128);
    CHECK_EQ(cfg.ch[0].off_level, 118);
    CHECK_EQ(cfg.ch[0].min_ms, 100);
    CHECK_EQ(cfg.ch[0].loss, OUTPUT_LOSS_OFF);
    CHECK(!output_engine_sanitize(&cfg));
}

static void test_off_at_boot_and_without_data(void)
{
    setup(8);
    step(0);
    for (int i = 0; i < 8; i++) CHECK_EQ(out[i], 0);
    output_status_t st;
    output_engine_status(&eng, 0, &st);
    CHECK_EQ(st.why, OUTPUT_WHY_NO_DATA);
    /* a level above the threshold without "live" does nothing */
    in[0].level = 255;
    step(1000);
    CHECK_EQ(out[0], 0);
}

static void test_thresholds_and_hysteresis(void)
{
    setup(1);
    live(0, 127); step(0);    CHECK_EQ(out[0], 0);
    live(0, 128); step(1000); CHECK_EQ(out[0], 1);
    live(0, 119); step(2000); CHECK_EQ(out[0], 1);   /* dead band: stays on */
    live(0, 118); step(3000); CHECK_EQ(out[0], 0);
    live(0, 127); step(4000); CHECK_EQ(out[0], 0);   /* dead band: stays off */
    live(0, 255); step(5000); CHECK_EQ(out[0], 1);
    live(0, 0);   step(6000); CHECK_EQ(out[0], 0);
}

static void test_minimum_time_uses_latest_value(void)
{
    setup(1);
    live(0, 255); step(0);   CHECK_EQ(out[0], 1);      /* first change is never held */
    live(0, 0);   step(10);  CHECK_EQ(out[0], 1);      /* held: 100 ms */
    CHECK_EQ(output_engine_next_ms(&eng, 10), 90);
    live(0, 255); step(50);  CHECK_EQ(out[0], 1);
    live(0, 0);   step(99);  CHECK_EQ(out[0], 1);
    step(100);               CHECK_EQ(out[0], 0);      /* applied at 100 ms, latest value */
    live(0, 255); step(150); CHECK_EQ(out[0], 0);
    live(0, 0);   step(250); CHECK_EQ(out[0], 0);      /* went back before the time ended: no change */
    CHECK_EQ(output_engine_next_ms(&eng, 250), 0);
}

static void test_minimum_time_zero(void)
{
    setup(1);
    cfg.ch[0].min_ms = 0;
    output_engine_set_config(&eng, &cfg);
    live(0, 255); step(0); CHECK_EQ(out[0], 1);
    live(0, 0);   step(0); CHECK_EQ(out[0], 0);
    live(0, 255); step(1); CHECK_EQ(out[0], 1);
}

static void test_surge_delay(void)
{
    setup(4);
    cfg.surge_ms = 200;
    output_engine_set_config(&eng, &cfg);
    for (int i = 0; i < 4; i++) live(i, 255);
    step(0);   CHECK_EQ(out[0], 1); CHECK_EQ(out[1], 0); CHECK_EQ(out[2], 0);
    step(199); CHECK_EQ(out[1], 0);
    step(200); CHECK_EQ(out[1], 1); CHECK_EQ(out[2], 0);
    step(400); CHECK_EQ(out[2], 1);
    step(600); CHECK_EQ(out[3], 1);
    /* switching off is never delayed */
    for (int i = 0; i < 4; i++) live(i, 0);
    step(800); for (int i = 0; i < 4; i++) CHECK_EQ(out[i], 0);
}

static void test_loss_actions(void)
{
    setup(3);
    cfg.ch[0].loss = OUTPUT_LOSS_OFF;
    cfg.ch[1].loss = OUTPUT_LOSS_STAY;
    cfg.ch[2].loss = OUTPUT_LOSS_ON;
    output_engine_set_config(&eng, &cfg);
    live(0, 255); live(1, 255); live(2, 0);
    step(0);
    CHECK_EQ(out[0], 1); CHECK_EQ(out[1], 1); CHECK_EQ(out[2], 0);
    for (int i = 0; i < 3; i++) in[i].data = OUTPUT_DATA_LOST;
    step(1000);
    CHECK_EQ(out[0], 0); CHECK_EQ(out[1], 1); CHECK_EQ(out[2], 1);
    output_status_t st;
    output_engine_status(&eng, 1, &st);
    CHECK_EQ(st.why, OUTPUT_WHY_LOSS);
    /* data back: follows it again */
    live(0, 255); live(1, 0); live(2, 0);
    step(2000);
    CHECK_EQ(out[0], 1); CHECK_EQ(out[1], 0); CHECK_EQ(out[2], 0);
}

static void test_test_override_and_release(void)
{
    setup(2);
    live(0, 0);
    step(0);
    output_engine_test(&eng, 0, 1, 0);
    step(1);   CHECK_EQ(out[0], 1);
    output_status_t st;
    output_engine_status(&eng, 0, &st);
    CHECK_EQ(st.why, OUTPUT_WHY_TEST);
    CHECK_EQ(st.test_left_ms, OUTPUT_TEST_MS - 1);
    step(OUTPUT_TEST_MS - 1); CHECK_EQ(out[0], 1);
    step(OUTPUT_TEST_MS);     CHECK_EQ(out[0], 0);   /* 30 s later it follows data */
    output_engine_test(&eng, 1, 1, 40000);
    step(40000); CHECK_EQ(out[1], 1);
    output_engine_test(&eng, 1, -1, 40200);
    step(40200); CHECK_EQ(out[1], 0);
}

static void test_all_off_ignores_minimum_time(void)
{
    setup(2);
    cfg.ch[0].min_ms = 5000;
    output_engine_set_config(&eng, &cfg);
    live(0, 255); live(1, 255);
    step(0);
    output_engine_test(&eng, 1, 1, 0);
    output_engine_all_off(&eng, true, 10);
    step(10);
    CHECK_EQ(out[0], 0); CHECK_EQ(out[1], 0);
    output_status_t st;
    output_engine_status(&eng, 1, &st);
    CHECK_EQ(st.why, OUTPUT_WHY_ALL_OFF);
    CHECK_EQ(st.test, -1);                 /* "all off" cancels tests */
    step(10 + OUTPUT_TEST_MS - 1); CHECK_EQ(out[0], 0);
    step(10 + OUTPUT_TEST_MS);     CHECK_EQ(out[0], 1); CHECK_EQ(out[1], 1);
    /* released early */
    output_engine_all_off(&eng, true, 50000);
    step(50000); CHECK_EQ(out[1], 0);
    output_engine_all_off(&eng, false, 50001);
    step(60000); CHECK_EQ(out[1], 1);
}

static void test_level_channel(void)
{
    setup(2);
    cfg.ch[0].kind = OUTPUT_KIND_LEVEL;
    cfg.ch[0].loss = OUTPUT_LOSS_STAY;
    cfg.ch[1].kind = OUTPUT_KIND_LEVEL;
    cfg.ch[1].wide = true;
    cfg.ch[1].loss = OUTPUT_LOSS_VALUE;
    cfg.ch[1].loss_value = 1234;
    cfg.ch[1].range_min = 1000;
    cfg.ch[1].range_max = 2000;
    output_engine_set_config(&eng, &cfg);
    step(0);
    CHECK_EQ(out[0], 0); CHECK_EQ(out[1], 1000);      /* level 0 before data */
    live(0, 255); live(1, 0xFF); in[1].fine = 0xFF;
    step(1);
    CHECK_EQ(out[0], 65535); CHECK_EQ(out[1], 2000);
    live(0, 128); live(1, 0x80); in[1].fine = 0x00;
    step(2);
    CHECK_EQ(out[0], 128 * 257); CHECK_EQ(out[1], 1000 + (1000 * 0x8000) / 65535);
    in[0].data = in[1].data = OUTPUT_DATA_LOST;
    step(3);
    CHECK_EQ(out[0], 128 * 257); CHECK_EQ(out[1], 1234);
    output_engine_test(&eng, 0, 777, 4);
    step(4); CHECK_EQ(out[0], 777);
}

static void test_sanitize(void)
{
    output_engine_defaults(&cfg, 20);
    CHECK_EQ(cfg.count, OUTPUT_MAX);
    cfg.ch[0].on_level = 100; cfg.ch[0].off_level = 150;
    cfg.ch[1].on_level = 0;
    cfg.ch[2].kind = 9; cfg.ch[2].loss = 9;
    cfg.ch[3].loss = OUTPUT_LOSS_VALUE;               /* not for switches */
    cfg.ch[4].min_ms = 65000;
    cfg.surge_ms = 60000;
    CHECK(output_engine_sanitize(&cfg));
    CHECK_EQ(cfg.ch[0].off_level, 99);
    CHECK_EQ(cfg.ch[1].on_level, 1); CHECK_EQ(cfg.ch[1].off_level, 0);
    CHECK_EQ(cfg.ch[2].kind, OUTPUT_KIND_SWITCH); CHECK_EQ(cfg.ch[2].loss, OUTPUT_LOSS_OFF);
    CHECK_EQ(cfg.ch[3].loss, OUTPUT_LOSS_OFF);
    CHECK_EQ(cfg.ch[4].min_ms, OUTPUT_MIN_MS_MAX);
    CHECK_EQ(cfg.surge_ms, OUTPUT_SURGE_MS_MAX);
    CHECK(!output_engine_sanitize(&cfg));
    output_channel_config_t c = cfg.ch[0];
    c.off_level = c.on_level;
    CHECK(output_channel_problem(&c) != NULL);
}

static void test_patch_consecutive(void)
{
    output_engine_defaults(&cfg, 8);
    output_patch_t p;
    memset(&p, 0, sizeof(p));
    p.mode = OUTPUT_PATCH_CONSECUTIVE;
    p.universe = 2;
    p.start = 505;
    CHECK(!output_patch_sanitize(&p, &cfg));
    output_patch_entry_t r[OUTPUT_MAX];
    output_patch_resolve(&p, &cfg, r);
    CHECK_EQ(r[0].universe, 2); CHECK_EQ(r[0].address, 505);
    CHECK_EQ(r[7].address, 512);
    CHECK_EQ(output_patch_universes(&p, &cfg), 0x02);
    p.start = 506;                                  /* relay 8 would be past 512 */
    CHECK(output_patch_sanitize(&p, &cfg));
    CHECK_EQ(p.start, 505);
    p.start = 0;
    CHECK(output_patch_sanitize(&p, &cfg));
    CHECK_EQ(p.start, 1);
    /* 16-bit level channels take two addresses */
    cfg.ch[0].kind = OUTPUT_KIND_LEVEL;
    cfg.ch[0].wide = true;
    CHECK_EQ(output_patch_footprint(&cfg), 9);
    p.start = 10;
    output_patch_resolve(&p, &cfg, r);
    CHECK_EQ(r[0].address, 10); CHECK_EQ(r[1].address, 12);
}

static void test_patch_custom(void)
{
    output_engine_defaults(&cfg, 3);
    output_patch_t p;
    memset(&p, 0, sizeof(p));
    p.mode = OUTPUT_PATCH_CUSTOM;
    p.universe = 1;
    p.start = 1;
    p.custom[0] = (output_patch_entry_t){1, 10};
    p.custom[1] = (output_patch_entry_t){4, 512};
    p.custom[2] = (output_patch_entry_t){0, 0};       /* not patched */
    CHECK(!output_patch_sanitize(&p, &cfg));
    output_patch_entry_t r[OUTPUT_MAX];
    output_patch_resolve(&p, &cfg, r);
    CHECK_EQ(r[0].universe, 1); CHECK_EQ(r[0].address, 10);
    CHECK_EQ(r[1].universe, 4); CHECK_EQ(r[1].address, 512);
    CHECK_EQ(r[2].universe, 0);
    CHECK_EQ(output_patch_universes(&p, &cfg), 0x09);
    p.custom[0] = (output_patch_entry_t){9, 600};
    p.custom[1] = (output_patch_entry_t){2, 0};
    CHECK(output_patch_sanitize(&p, &cfg));
    CHECK_EQ(p.custom[0].universe, 0); CHECK_EQ(p.custom[0].address, 0);
    CHECK_EQ(p.custom[1].address, 1);
}

static void test_names(void)
{
    CHECK_STR(output_kind_name(OUTPUT_KIND_LEVEL), "level");
    CHECK_EQ(output_kind_from_name("switch"), OUTPUT_KIND_SWITCH);
    CHECK_EQ(output_kind_from_name("x"), -1);
    CHECK_STR(output_loss_name(OUTPUT_LOSS_STAY), "stay");
    CHECK_EQ(output_loss_from_name("on"), OUTPUT_LOSS_ON);
    CHECK_EQ(output_loss_from_name(NULL), -1);
}

static void test_time_wrap(void)
{
    setup(1);
    uint32_t t0 = 0xFFFFFFF0u;
    live(0, 255); step(t0); CHECK_EQ(out[0], 1);
    live(0, 0);   step(t0 + 50); CHECK_EQ(out[0], 1);
    step(t0 + 100); CHECK_EQ(out[0], 0);             /* across the wrap */
    output_engine_test(&eng, 0, 1, t0 + 200);
    step(t0 + 300); CHECK_EQ(out[0], 1);
    step(t0 + 200 + OUTPUT_TEST_MS); CHECK_EQ(out[0], 0);
}

int main(void)
{
    RUN(test_defaults);
    RUN(test_off_at_boot_and_without_data);
    RUN(test_thresholds_and_hysteresis);
    RUN(test_minimum_time_uses_latest_value);
    RUN(test_minimum_time_zero);
    RUN(test_surge_delay);
    RUN(test_loss_actions);
    RUN(test_test_override_and_release);
    RUN(test_all_off_ignores_minimum_time);
    RUN(test_level_channel);
    RUN(test_sanitize);
    RUN(test_patch_consecutive);
    RUN(test_patch_custom);
    RUN(test_names);
    RUN(test_time_wrap);
    return test_summary();
}
