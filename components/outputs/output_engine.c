/**
 * @file output_engine.c
 * @brief Switching and level rules (see output_engine.h)
 */
#include "output_engine.h"
#include <string.h>

/* true once @p now has reached @p until (works across the 49-day wrap for
 * intervals under 24 days) */
static inline bool reached(uint32_t now, uint32_t until)
{
    return (int32_t)(now - until) >= 0;
}

static inline uint32_t left(uint32_t now, uint32_t until)
{
    return reached(now, until) ? 0 : until - now;
}

// ============================================================================
// Settings
// ============================================================================

static void channel_defaults(output_channel_config_t *c)
{
    memset(c, 0, sizeof(*c));
    c->kind = OUTPUT_KIND_SWITCH;
    c->loss = OUTPUT_LOSS_OFF;
    c->on_level = OUTPUT_ON_LEVEL_DEFAULT;
    c->off_level = OUTPUT_OFF_LEVEL_DEFAULT;
    c->min_ms = OUTPUT_MIN_MS_DEFAULT;
    c->wide = false;
    c->range_min = 0;
    c->range_max = 65535;
    c->loss_value = 0;
}

void output_engine_defaults(output_engine_config_t *cfg, uint8_t count)
{
    memset(cfg, 0, sizeof(*cfg));
    cfg->count = count > OUTPUT_MAX ? OUTPUT_MAX : count;
    cfg->surge_ms = 0;
    for (int i = 0; i < OUTPUT_MAX; i++) channel_defaults(&cfg->ch[i]);
}

const char *output_channel_problem(const output_channel_config_t *c)
{
    if (c->kind > OUTPUT_KIND_LAST) return "Unknown output kind";
    if (c->loss > OUTPUT_LOSS_LAST) return "Unknown loss action";
    if (c->kind == OUTPUT_KIND_SWITCH) {
        if (c->on_level < 1) return "The on level must be 1-255";
        if (c->off_level >= c->on_level) return "The off level must be below the on level";
        if (c->min_ms > OUTPUT_MIN_MS_MAX) return "The minimum time must be 0-60000 ms";
    }
    return NULL;
}

bool output_engine_sanitize(output_engine_config_t *cfg)
{
    bool changed = false;
    if (cfg->count > OUTPUT_MAX) { cfg->count = OUTPUT_MAX; changed = true; }
    if (cfg->surge_ms > OUTPUT_SURGE_MS_MAX) { cfg->surge_ms = OUTPUT_SURGE_MS_MAX; changed = true; }
    for (int i = 0; i < OUTPUT_MAX; i++) {
        output_channel_config_t *c = &cfg->ch[i];
        if (c->kind > OUTPUT_KIND_LAST) { c->kind = OUTPUT_KIND_SWITCH; changed = true; }
        if (c->loss > OUTPUT_LOSS_LAST) { c->loss = OUTPUT_LOSS_OFF; changed = true; }
        if (c->kind == OUTPUT_KIND_SWITCH && c->loss == OUTPUT_LOSS_VALUE) {
            c->loss = OUTPUT_LOSS_OFF;
            changed = true;
        }
        if (c->on_level < 1) { c->on_level = 1; changed = true; }
        if (c->off_level >= c->on_level) { c->off_level = (uint8_t)(c->on_level - 1); changed = true; }
        if (c->min_ms > OUTPUT_MIN_MS_MAX) { c->min_ms = OUTPUT_MIN_MS_MAX; changed = true; }
        if (c->kind == OUTPUT_KIND_SWITCH && c->wide) { c->wide = false; changed = true; }
    }
    return changed;
}

// ============================================================================
// Engine
// ============================================================================

void output_engine_init(output_engine_t *e, const output_engine_config_t *cfg)
{
    memset(e, 0, sizeof(*e));
    e->cfg = *cfg;
    output_engine_sanitize(&e->cfg);
    for (int i = 0; i < OUTPUT_MAX; i++) {
        e->c[i].test = -1;
        e->c[i].why = OUTPUT_WHY_NO_DATA;
        if (e->cfg.ch[i].kind == OUTPUT_KIND_LEVEL) {
            e->c[i].value = e->c[i].target = e->c[i].from_data = e->cfg.ch[i].range_min;
        }
    }
}

void output_engine_set_config(output_engine_t *e, const output_engine_config_t *cfg)
{
    output_engine_config_t old = e->cfg;
    e->cfg = *cfg;
    output_engine_sanitize(&e->cfg);
    for (int i = 0; i < OUTPUT_MAX; i++) {
        if (old.ch[i].kind != e->cfg.ch[i].kind) {
            /* a channel that changes kind starts again from off */
            uint16_t off = e->cfg.ch[i].kind == OUTPUT_KIND_LEVEL ? e->cfg.ch[i].range_min : 0;
            e->c[i].value = e->c[i].target = off;
            e->c[i].logic = false;
            e->c[i].test = -1;
        }
    }
}

static uint16_t scale(const output_channel_config_t *c, uint16_t v16)
{
    int32_t lo = c->range_min, hi = c->range_max;
    return (uint16_t)(lo + ((int64_t)(hi - lo) * v16) / 65535);
}

/* Where channel @p i should be, from data, loss, tests and "all off" */
static uint16_t target_of(output_engine_t *e, int i, const output_input_t *in, uint32_t now)
{
    const output_channel_config_t *c = &e->cfg.ch[i];
    bool sw = c->kind == OUTPUT_KIND_SWITCH;
    uint16_t off = sw ? 0 : c->range_min;
    uint16_t full = sw ? 1 : c->range_max;
    output_chan_state_t *s = &e->c[i];

    if (s->test >= 0 && reached(now, s->test_until)) s->test = -1;

    /* data first, so the hysteresis follows it even while overridden */
    uint16_t t;
    uint8_t why;
    switch (in->data) {
        case OUTPUT_DATA_LIVE:
            why = OUTPUT_WHY_DATA;
            if (sw) {
                if (in->level >= c->on_level) s->logic = true;
                else if (in->level <= c->off_level) s->logic = false;
                t = s->logic;
            } else {
                uint16_t v = c->wide ? (uint16_t)(in->level << 8 | in->fine)
                                     : (uint16_t)(in->level * 257u);
                t = scale(c, v);
                s->from_data = t;
            }
            break;
        case OUTPUT_DATA_LOST:
            why = OUTPUT_WHY_LOSS;
            switch (c->loss) {
                case OUTPUT_LOSS_STAY:  t = sw ? s->logic : s->from_data; break;
                case OUTPUT_LOSS_ON:    t = full; s->logic = sw ? true : s->logic; break;
                case OUTPUT_LOSS_VALUE: t = sw ? 0 : c->loss_value; break;
                case OUTPUT_LOSS_OFF:
                default:                t = off; s->logic = false; break;
            }
            break;
        case OUTPUT_DATA_NONE:
        default:
            why = OUTPUT_WHY_NO_DATA;
            t = off;
            s->logic = false;
            break;
    }
    if (e->all_off) {
        t = off;
        why = OUTPUT_WHY_ALL_OFF;
    } else if (s->test >= 0) {
        t = sw ? (s->test ? 1 : 0) : (uint16_t)s->test;
        why = OUTPUT_WHY_TEST;
    }
    s->why = why;
    return t;
}

bool output_engine_step(output_engine_t *e, const output_input_t *in, uint32_t now,
                        uint16_t *out)
{
    bool changed = false;
    e->now = now;
    if (e->all_off && reached(now, e->all_off_until)) e->all_off = false;

    for (int i = 0; i < e->cfg.count; i++) {
        const output_channel_config_t *c = &e->cfg.ch[i];
        output_chan_state_t *s = &e->c[i];
        uint16_t t = target_of(e, i, &in[i], now);
        s->target = t;

        if (t != s->value) {
            bool go = true;
            if (c->kind == OUTPUT_KIND_SWITCH) {
                /* "all off" never waits; everything else keeps the minimum time */
                if (!e->all_off && s->changed_once && (now - s->changed_ms) < c->min_ms) go = false;
                if (go && t && e->cfg.surge_ms && e->any_on &&
                    (now - e->last_on_ms) < e->cfg.surge_ms) {
                    go = false;
                }
            }
            if (go) {
                s->value = t;
                s->changed_once = true;
                s->changed_ms = now;
                if (c->kind == OUTPUT_KIND_SWITCH && t) {
                    e->any_on = true;
                    e->last_on_ms = now;
                }
                changed = true;
            }
        }
        out[i] = s->value;
    }
    return changed;
}

void output_engine_test(output_engine_t *e, uint8_t ch, int32_t value, uint32_t now)
{
    if (ch >= OUTPUT_MAX) return;
    if (value > 65535) value = 65535;
    e->c[ch].test = value < 0 ? -1 : value;
    e->c[ch].test_until = now + OUTPUT_TEST_MS;
}

void output_engine_all_off(output_engine_t *e, bool on, uint32_t now)
{
    e->all_off = on;
    e->all_off_until = now + OUTPUT_TEST_MS;
    if (on) {
        for (int i = 0; i < OUTPUT_MAX; i++) e->c[i].test = -1;
    }
}

void output_engine_status(const output_engine_t *e, uint8_t ch, output_status_t *st)
{
    memset(st, 0, sizeof(*st));
    st->test = -1;
    if (ch >= OUTPUT_MAX) return;
    st->value = e->c[ch].value;
    st->target = e->c[ch].target;
    st->why = e->c[ch].why;
    st->test = e->c[ch].test;
    if (e->all_off) st->test_left_ms = left(e->now, e->all_off_until);
    else if (st->test >= 0) st->test_left_ms = left(e->now, e->c[ch].test_until);
}

uint32_t output_engine_next_ms(const output_engine_t *e, uint32_t now)
{
    uint32_t best = 0;
#define TAKE(ms) do { uint32_t m_ = (ms); if (m_ && (!best || m_ < best)) best = m_; } while (0)
    if (e->all_off) TAKE(left(now, e->all_off_until) ? left(now, e->all_off_until) : 1);
    for (int i = 0; i < e->cfg.count; i++) {
        const output_channel_config_t *c = &e->cfg.ch[i];
        if (e->c[i].test >= 0) TAKE(left(now, e->c[i].test_until) ? left(now, e->c[i].test_until) : 1);
        if (e->c[i].target == e->c[i].value || c->kind != OUTPUT_KIND_SWITCH) continue;
        uint32_t wait = 1;
        if (e->c[i].changed_once && (now - e->c[i].changed_ms) < c->min_ms) {
            wait = c->min_ms - (now - e->c[i].changed_ms);
        }
        if (e->c[i].target && e->cfg.surge_ms && e->any_on && (now - e->last_on_ms) < e->cfg.surge_ms) {
            uint32_t s = e->cfg.surge_ms - (now - e->last_on_ms);
            if (s > wait) wait = s;
        }
        TAKE(wait);
    }
#undef TAKE
    return best;
}

// ============================================================================
// Patch
// ============================================================================

uint8_t output_channel_width(const output_channel_config_t *c)
{
    return (c->kind == OUTPUT_KIND_LEVEL && c->wide) ? 2 : 1;
}

uint16_t output_patch_footprint(const output_engine_config_t *cfg)
{
    uint16_t n = 0;
    for (int i = 0; i < cfg->count && i < OUTPUT_MAX; i++) n += output_channel_width(&cfg->ch[i]);
    return n;
}

void output_patch_resolve(const output_patch_t *p, const output_engine_config_t *cfg,
                          output_patch_entry_t out[OUTPUT_MAX])
{
    memset(out, 0, sizeof(output_patch_entry_t) * OUTPUT_MAX);
    uint32_t addr = p->start;
    for (int i = 0; i < cfg->count && i < OUTPUT_MAX; i++) {
        uint8_t w = output_channel_width(&cfg->ch[i]);
        output_patch_entry_t e;
        if (p->mode == OUTPUT_PATCH_CUSTOM) {
            e = p->custom[i];
        } else {
            e.universe = p->universe;
            e.address = (uint16_t)addr;
            addr += w;
        }
        if (e.universe < 1 || e.universe > OUTPUT_UNIVERSES_MAX ||
            e.address < 1 || e.address + w - 1 > 512) {
            e.universe = 0;
            e.address = 0;
        }
        out[i] = e;
    }
}

bool output_patch_sanitize(output_patch_t *p, const output_engine_config_t *cfg)
{
    bool changed = false;
    if (p->mode > OUTPUT_PATCH_CUSTOM) { p->mode = OUTPUT_PATCH_CONSECUTIVE; changed = true; }
    if (p->universe < 1 || p->universe > OUTPUT_UNIVERSES_MAX) { p->universe = 1; changed = true; }
    uint16_t fp = output_patch_footprint(cfg);
    uint16_t max_start = fp ? (uint16_t)(513 - fp) : 512;
    if (p->start < 1) { p->start = 1; changed = true; }
    if (p->start > max_start) { p->start = max_start; changed = true; }
    for (int i = 0; i < OUTPUT_MAX; i++) {
        output_patch_entry_t *e = &p->custom[i];
        uint8_t w = output_channel_width(&cfg->ch[i]);
        if (e->universe > OUTPUT_UNIVERSES_MAX) { e->universe = 0; changed = true; }
        if (e->universe == 0) {
            if (e->address) { e->address = 0; changed = true; }
            continue;
        }
        if (e->address < 1) { e->address = 1; changed = true; }
        if (e->address > 513 - w) { e->address = (uint16_t)(513 - w); changed = true; }
    }
    return changed;
}

uint8_t output_patch_universes(const output_patch_t *p, const output_engine_config_t *cfg)
{
    output_patch_entry_t r[OUTPUT_MAX];
    output_patch_resolve(p, cfg, r);
    uint8_t mask = 0;
    for (int i = 0; i < cfg->count && i < OUTPUT_MAX; i++) {
        if (r[i].universe) mask |= (uint8_t)(1u << (r[i].universe - 1));
    }
    return mask;
}

// ============================================================================
// Names
// ============================================================================

static const char *const k_kinds[] = {"switch", "level"};
static const char *const k_losses[] = {"off", "stay", "on", "value"};

const char *output_kind_name(uint8_t kind)
{
    return kind <= OUTPUT_KIND_LAST ? k_kinds[kind] : "switch";
}

int output_kind_from_name(const char *s)
{
    for (int i = 0; s && i <= OUTPUT_KIND_LAST; i++) {
        if (strcmp(s, k_kinds[i]) == 0) return i;
    }
    return -1;
}

const char *output_loss_name(uint8_t loss)
{
    return loss <= OUTPUT_LOSS_LAST ? k_losses[loss] : "off";
}

int output_loss_from_name(const char *s)
{
    for (int i = 0; s && i <= OUTPUT_LOSS_LAST; i++) {
        if (strcmp(s, k_losses[i]) == 0) return i;
    }
    return -1;
}
