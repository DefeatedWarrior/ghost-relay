/**
 * @file output_drivers.c
 * @brief The node's output groups: start, write, and the safety paths
 *
 * Safety (docs/DESIGN.md): outputs start off; esp_restart() runs a shutdown
 * handler that puts them off; a panic puts them off before the core dump is
 * written (esp_panic_handler is wrapped, see CMakeLists.txt). The panic path
 * only reads internal RAM: a copy of each group and its panic function.
 */
#include <stdio.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_system.h"
#include "output_driver.h"

static const char *TAG = "outputs";

/* ---- Drivers compiled in: add new ones here --------------------------- */
extern const output_driver_t out_gpio_driver;

static const output_driver_t *const k_drivers[] = {
    &out_gpio_driver,
};

const output_driver_t *output_driver_find(uint8_t id)
{
    for (size_t i = 0; i < sizeof(k_drivers) / sizeof(k_drivers[0]); i++) {
        if (k_drivers[i]->id == id) return k_drivers[i];
    }
    return NULL;
}

/* ---- Groups ------------------------------------------------------------ */

static DRAM_ATTR output_group_t s_group[BOARD_OUTPUT_GROUPS_MAX];
static DRAM_ATTR void (*s_panic[BOARD_OUTPUT_GROUPS_MAX])(output_group_t *);
static uint8_t s_groups;
static uint8_t s_count;
static uint16_t s_values[OUTPUT_MAX];
static uint8_t s_chan_group[OUTPUT_MAX];

static void shutdown_off(void)
{
    outputs_safe();
}

esp_err_t outputs_init(void)
{
    const board_hw_t *hw = board_hw();
    esp_err_t first_err = ESP_OK;
    s_groups = 0;
    s_count = 0;
    for (int gi = 0; gi < hw->output_group_count && gi < BOARD_OUTPUT_GROUPS_MAX; gi++) {
        const board_output_group_t *bg = &hw->output[gi];
        output_group_t *g = &s_group[s_groups];
        memset(g, 0, sizeof(*g));
        g->hw = bg;
        g->first = s_count;
        g->drv = output_driver_find(bg->driver);
        if (s_count + bg->count > OUTPUT_MAX) {
            ESP_LOGE(TAG, "More than %d outputs: group %d left out", OUTPUT_MAX, gi + 1);
            continue;
        }
        if (!g->drv) {
            snprintf(g->problem, sizeof(g->problem), "no driver %u in this firmware", bg->driver);
        } else {
            esp_err_t err = g->drv->init(g);
            g->ok = err == ESP_OK;
            if (!g->ok && !g->problem[0]) snprintf(g->problem, sizeof(g->problem), "%s", esp_err_to_name(err));
            if (err != ESP_OK && first_err == ESP_OK) first_err = err;
        }
        if (g->problem[0]) ESP_LOGE(TAG, "Outputs %u-%u: %s", g->first + 1, g->first + bg->count, g->problem);
        for (int c = 0; c < bg->count; c++) s_chan_group[s_count + c] = s_groups;
        s_panic[s_groups] = g->drv ? g->drv->panic_safe : NULL;
        s_count += bg->count;
        s_groups++;
    }
    memset(s_values, 0, sizeof(s_values));
    if (s_groups) {
        esp_register_shutdown_handler(shutdown_off);
        ESP_LOGI(TAG, "%u output channels in %u group(s), all off", s_count, s_groups);
    }
    return first_err;
}

uint8_t outputs_count(void)
{
    return s_count;
}

uint8_t outputs_kinds(uint8_t ch)
{
    if (ch >= s_count) return 0;
    const output_group_t *g = &s_group[s_chan_group[ch]];
    return g->drv ? g->drv->kinds : 0;
}

esp_err_t outputs_write(const uint16_t *values)
{
    esp_err_t res = ESP_OK;
    for (int gi = 0; gi < s_groups; gi++) {
        output_group_t *g = &s_group[gi];
        if (!g->drv || !g->state) continue;
        esp_err_t err = g->drv->write(g, &values[g->first]);
        if (err != ESP_OK) res = err;
        if (g->drv->health && !g->drv->health(g)) {
            if (g->ok) ESP_LOGE(TAG, "Outputs %u-%u (%s) stopped answering", g->first + 1,
                                g->first + g->hw->count, g->drv->name);
            g->ok = false;
            snprintf(g->problem, sizeof(g->problem), "%s outputs not answering", g->drv->name);
        }
    }
    memcpy(s_values, values, sizeof(uint16_t) * s_count);
    return res;
}

void outputs_get(uint16_t *values)
{
    memcpy(values, s_values, sizeof(uint16_t) * s_count);
}

void outputs_safe(void)
{
    for (int gi = 0; gi < s_groups; gi++) {
        output_group_t *g = &s_group[gi];
        if (g->drv && g->state) g->drv->safe(g);
    }
    memset(s_values, 0, sizeof(s_values));
}

bool outputs_ok(const char **why)
{
    for (int gi = 0; gi < s_groups; gi++) {
        if (!s_group[gi].ok) {
            if (why) *why = s_group[gi].problem;
            return false;
        }
    }
    if (why) *why = NULL;
    return true;
}

const char *outputs_driver_name(uint8_t ch)
{
    if (ch >= s_count) return "";
    const output_group_t *g = &s_group[s_chan_group[ch]];
    return g->drv ? g->drv->name : "none";
}

/* ---- Panic: outputs off before the core dump ---------------------------- */

struct panic_info_t;
void __real_esp_panic_handler(struct panic_info_t *info);

void IRAM_ATTR __wrap_esp_panic_handler(struct panic_info_t *info)
{
    for (int gi = 0; gi < BOARD_OUTPUT_GROUPS_MAX; gi++) {
        if (s_panic[gi]) s_panic[gi](&s_group[gi]);
    }
    __real_esp_panic_handler(info);
}
