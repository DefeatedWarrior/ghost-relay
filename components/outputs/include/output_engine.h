/**
 * @file output_engine.h
 * @brief From DMX levels to output channel values: switching and level rules
 *
 * Pure logic, no hardware and no clock of its own (time comes in as ms), so
 * the host tests run it unchanged. The output task (main/app_outputs.c) feeds
 * it each channel's patched level and the state of its universe, and writes
 * what it returns to the output drivers. docs/DESIGN.md has the model.
 *
 * Channel kinds:
 *   switch  on at or above on_level, off at or below off_level, unchanged in
 *           between; at most one change per min_ms (a change held back is made
 *           when the time ends, from the latest level); channels switching on
 *           together are spaced surge_ms apart (lowest channel first).
 *   level   the level as it is (8 bit) or coarse + fine (16 bit), scaled to
 *           range_min..range_max of 0-65535.
 * Both: off / zero before any data arrived; each has its own action once its
 * universe is lost. A test value from the web page (30 s), and "all off"
 * (30 s, ignores min_ms), override the data. Identify never changes outputs.
 */
#ifndef OUTPUT_ENGINE_H
#define OUTPUT_ENGINE_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define OUTPUT_MAX             16
#define OUTPUT_UNIVERSES_MAX    4
#define OUTPUT_TEST_MS      30000   /* a web test value or "all off" lasts this long */

#define OUTPUT_ON_LEVEL_DEFAULT   128
#define OUTPUT_OFF_LEVEL_DEFAULT  118
#define OUTPUT_MIN_MS_DEFAULT     100
#define OUTPUT_MIN_MS_MAX       60000
#define OUTPUT_SURGE_MS_MAX     10000

typedef enum {
    OUTPUT_KIND_SWITCH = 0,     /* relay, solid-state relay, digital out */
    OUTPUT_KIND_LEVEL,          /* analogue out, PWM, dimmer */
} output_kind_t;
#define OUTPUT_KIND_LAST OUTPUT_KIND_LEVEL

/* What a channel does once its universe is lost (not before any data) */
typedef enum {
    OUTPUT_LOSS_OFF = 0,        /* switch off / level 0 */
    OUTPUT_LOSS_STAY,           /* keep the last state / level */
    OUTPUT_LOSS_ON,             /* switch on / level full */
    OUTPUT_LOSS_VALUE,          /* level: loss_value (switch: as OFF) */
} output_loss_t;
#define OUTPUT_LOSS_LAST OUTPUT_LOSS_VALUE

/* State of the universe a channel is patched to */
typedef enum {
    OUTPUT_DATA_NONE = 0,       /* nothing since power-on (or not patched) */
    OUTPUT_DATA_LIVE,
    OUTPUT_DATA_LOST,           /* data was there and stopped */
} output_data_t;

/* Why a channel has its value now */
typedef enum {
    OUTPUT_WHY_NO_DATA = 0,
    OUTPUT_WHY_DATA,
    OUTPUT_WHY_LOSS,
    OUTPUT_WHY_TEST,
    OUTPUT_WHY_ALL_OFF,
} output_why_t;

typedef struct {
    uint8_t kind;               /* output_kind_t (the driver decides what is possible) */
    uint8_t loss;               /* output_loss_t */
    /* switch */
    uint8_t on_level;           /* 1-255 */
    uint8_t off_level;          /* 0..on_level-1 */
    uint16_t min_ms;            /* 0..OUTPUT_MIN_MS_MAX */
    /* level */
    bool wide;                  /* 16 bit: two addresses, coarse then fine */
    uint16_t range_min;         /* value at level 0 */
    uint16_t range_max;         /* value at full */
    uint16_t loss_value;        /* OUTPUT_LOSS_VALUE */
} output_channel_config_t;

typedef struct {
    uint8_t count;              /* channels in use, 0..OUTPUT_MAX */
    uint16_t surge_ms;          /* 0..OUTPUT_SURGE_MS_MAX */
    output_channel_config_t ch[OUTPUT_MAX];
} output_engine_config_t;

/* One channel's input for a step */
typedef struct {
    uint8_t data;               /* output_data_t */
    uint8_t level;              /* the patched address */
    uint8_t fine;               /* the next address (16-bit level channels) */
} output_input_t;

typedef struct {
    uint16_t value;             /* switch: 0 / 1; level: 0-65535 */
    uint16_t target;            /* where it is going (switch held by min_ms / surge) */
    uint8_t why;                /* output_why_t of target */
    int32_t test;               /* web test value, -1 = none */
    uint32_t test_left_ms;
} output_status_t;

typedef struct {
    uint16_t value;             /* what the channel is at */
    uint16_t target;
    uint16_t from_data;         /* level: last value data gave (loss "stay") */
    bool logic;                 /* switch: last decision from data (hysteresis) */
    bool changed_once;
    uint32_t changed_ms;
    int32_t test;
    uint32_t test_until;
    uint8_t why;
} output_chan_state_t;

typedef struct {
    output_engine_config_t cfg;
    output_chan_state_t c[OUTPUT_MAX];
    bool all_off;
    uint32_t all_off_until;
    bool any_on;
    uint32_t last_on_ms;
    uint32_t now;
} output_engine_t;

/** Factory settings for @p count switch channels */
void output_engine_defaults(output_engine_config_t *cfg, uint8_t count);
/** Clamp every field; true if anything changed */
bool output_engine_sanitize(output_engine_config_t *cfg);
/** Why @p c cannot be used (a sentence), or NULL */
const char *output_channel_problem(const output_channel_config_t *c);

/** Everything off, no tests */
void output_engine_init(output_engine_t *e, const output_engine_config_t *cfg);
/** New settings; channel states, tests and timers are kept */
void output_engine_set_config(output_engine_t *e, const output_engine_config_t *cfg);
/**
 * One step at @p now_ms: @p in has cfg.count entries. Writes each channel's
 * value to @p out (cfg.count entries). Returns true if any value changed.
 */
bool output_engine_step(output_engine_t *e, const output_input_t *in, uint32_t now_ms,
                        uint16_t *out);
/** Web test: channel @p ch (0-based) to @p value for OUTPUT_TEST_MS, -1 = release */
void output_engine_test(output_engine_t *e, uint8_t ch, int32_t value, uint32_t now_ms);
/** "All off" for OUTPUT_TEST_MS (@p on), or release it now */
void output_engine_all_off(output_engine_t *e, bool on, uint32_t now_ms);
void output_engine_status(const output_engine_t *e, uint8_t ch, output_status_t *st);
/** ms until a held-back change or a test ends (0 = nothing waiting) */
uint32_t output_engine_next_ms(const output_engine_t *e, uint32_t now_ms);

// ============================================================================
// Patch: which universe and address each channel follows
// ============================================================================

typedef enum {
    OUTPUT_PATCH_CONSECUTIVE = 0,   /* channel n at start + offset on one universe */
    OUTPUT_PATCH_CUSTOM,            /* universe and address per channel */
} output_patch_mode_t;

typedef struct {
    uint8_t universe;               /* output universe 1..OUTPUT_UNIVERSES_MAX, 0 = not patched */
    uint16_t address;               /* 1..512 */
} output_patch_entry_t;

typedef struct {
    uint8_t mode;                   /* output_patch_mode_t */
    uint8_t universe;               /* consecutive */
    uint16_t start;                 /* consecutive: address of channel 1 */
    output_patch_entry_t custom[OUTPUT_MAX];
} output_patch_t;

/** Addresses channel @p ch takes (2 for a 16-bit level, else 1) */
uint8_t output_channel_width(const output_channel_config_t *c);
/** DMX footprint of the consecutive patch: every channel's width added up */
uint16_t output_patch_footprint(const output_engine_config_t *cfg);
/** Where each channel reads from */
void output_patch_resolve(const output_patch_t *p, const output_engine_config_t *cfg,
                          output_patch_entry_t out[OUTPUT_MAX]);
/** Clamp: start so every channel fits, addresses 1..(513 - width); true if changed */
bool output_patch_sanitize(output_patch_t *p, const output_engine_config_t *cfg);
/** Bit u-1 set for every universe u some channel follows */
uint8_t output_patch_universes(const output_patch_t *p, const output_engine_config_t *cfg);

/* Names used in JSON */
const char *output_kind_name(uint8_t kind);
int output_kind_from_name(const char *s);
const char *output_loss_name(uint8_t loss);
int output_loss_from_name(const char *s);

#ifdef __cplusplus
}
#endif

#endif /* OUTPUT_ENGINE_H */
