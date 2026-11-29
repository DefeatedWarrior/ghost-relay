/*
 * The output task: output universes (merge engine) -> patch -> output engine
 * -> output drivers. docs/DESIGN.md, "Modular inputs and outputs".
 *
 * Runs on the DMX core at priority 10, watched by the task watchdog. It
 * steps when new data or a sync packet arrives (app_outputs_kick() from the
 * receive callbacks), and at least every OUTPUT_TICK_MS so minimum times,
 * surge delays, tests and losses are handled on time.
 */
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_task_wdt.h"
#include "cJSON.h"
#include "merge_engine.h"
#include "output_driver.h"
#include "app.h"

static const char *TAG = "outputs";

#define OUTPUT_TICK_MS      20
#define OUTPUT_REFRESH_MS   1000    /* write unchanged values again this often */
#define OUTPUT_TASK_PRIO    10
#define OUTPUT_TASK_STACK   4096

static output_engine_t s_eng;
static output_patch_entry_t s_patch[OUTPUT_MAX];
static uint8_t s_data[OUTPUT_UNIVERSES_MAX];        /* output_data_t per universe */
static uint8_t s_levels[OUTPUT_UNIVERSES_MAX][512];
static SemaphoreHandle_t s_lock;
static TaskHandle_t s_task;
static uint16_t s_footprint;
static volatile bool s_hold;     /* firmware update: everything off until restart */

static inline uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

void app_outputs_kick(void)
{
    TaskHandle_t t = s_task;
    if (t) xTaskNotifyGive(t);
}

/* Read every output universe a channel follows, then step the engine */
static void step(bool force_write)
{
    uint8_t used = 0;
    for (int i = 0; i < s_eng.cfg.count; i++) {
        if (s_patch[i].universe) used |= (uint8_t)(1u << (s_patch[i].universe - 1));
    }
    for (int k = 0; k < OUTPUT_UNIVERSES_MAX; k++) {
        uint8_t slot = MERGE_SLOT_OUTPUT(k + 1);
        if (!(used & (1u << k)) || !g_app.out_route[k].enabled ||
            merge_engine_get_output(slot, s_levels[k]) != ESP_OK) {
            s_data[k] = OUTPUT_DATA_NONE;
            continue;
        }
        s_data[k] = merge_engine_is_output_active(slot) ? OUTPUT_DATA_LIVE
                  : merge_engine_in_failsafe(slot)     ? OUTPUT_DATA_LOST
                                                       : OUTPUT_DATA_NONE;
    }

    output_input_t in[OUTPUT_MAX];
    memset(in, 0, sizeof(in));
    for (int i = 0; i < s_eng.cfg.count; i++) {
        const output_patch_entry_t *e = &s_patch[i];
        if (!e->universe) continue;
        int k = e->universe - 1;
        in[i].data = s_data[k];
        in[i].level = s_levels[k][e->address - 1];
        in[i].fine = e->address < 512 ? s_levels[k][e->address] : 0;
    }

    uint16_t values[OUTPUT_MAX];
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool changed = output_engine_step(&s_eng, in, now_ms(), values);
    xSemaphoreGive(s_lock);
    if (s_hold) {
        if (force_write) outputs_safe();
        return;
    }
    if (changed || force_write) {
        outputs_write(values);
    }
}

static void output_task(void *arg)
{
    (void)arg;
    esp_task_wdt_add(NULL);
    uint32_t last_write = now_ms();
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(OUTPUT_TICK_MS));
        esp_task_wdt_reset();
        uint32_t t = now_ms();
        bool refresh = t - last_write >= OUTPUT_REFRESH_MS;
        if (refresh) last_write = t;
        step(refresh);
    }
}

/* Channel kinds the drivers can do: a channel set to a kind its driver
 * can't do falls back to one it can */
static void fit_kinds(output_engine_config_t *cfg)
{
    for (int i = 0; i < cfg->count; i++) {
        uint8_t kinds = outputs_kinds((uint8_t)i);
        if (kinds & OUTPUT_KIND_BIT(cfg->ch[i].kind)) continue;
        cfg->ch[i].kind = (kinds & OUTPUT_KIND_BIT(OUTPUT_KIND_SWITCH)) ? OUTPUT_KIND_SWITCH : OUTPUT_KIND_LEVEL;
        cfg->ch[i].wide = false;
        output_engine_sanitize(cfg);
    }
}

void app_outputs_apply(const config_t *c)
{
    if (!s_lock) return;
    output_engine_config_t cfg = c->outputs.engine;
    cfg.count = outputs_count();
    fit_kinds(&cfg);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    output_engine_set_config(&s_eng, &cfg);
    output_patch_resolve(&c->outputs.patch, &s_eng.cfg, s_patch);
    s_footprint = output_patch_footprint(&s_eng.cfg);
    xSemaphoreGive(s_lock);
    app_outputs_kick();
}

void app_outputs_start(void)
{
    if (outputs_count() == 0 || s_task) return;
    s_lock = xSemaphoreCreateMutex();
    if (!s_lock) return;
    config_t *c = config_get();
    output_engine_config_t cfg = c->outputs.engine;
    cfg.count = outputs_count();
    fit_kinds(&cfg);
    output_engine_init(&s_eng, &cfg);
    output_patch_resolve(&c->outputs.patch, &s_eng.cfg, s_patch);
    s_footprint = output_patch_footprint(&s_eng.cfg);
    if (xTaskCreatePinnedToCore(output_task, "outputs", OUTPUT_TASK_STACK, NULL, OUTPUT_TASK_PRIO,
                                &s_task, BOARD_CORE_DMX) != pdPASS) {
        ESP_LOGE(TAG, "Output task not started: outputs stay off");
        s_task = NULL;
        return;
    }
    ESP_LOGI(TAG, "%u outputs follow the output universes", cfg.count);
}

void app_outputs_all_off(bool on)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    output_engine_all_off(&s_eng, on, now_ms());
    xSemaphoreGive(s_lock);
    ESP_LOGW(TAG, "All outputs off %s", on ? "for 30 s (web page)" : "released");
    app_outputs_kick();
}

esp_err_t app_outputs_test(uint8_t ch, int32_t value)
{
    if (!s_lock || ch >= s_eng.cfg.count) return ESP_ERR_INVALID_ARG;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    output_engine_test(&s_eng, ch, value, now_ms());
    xSemaphoreGive(s_lock);
    ESP_LOGI(TAG, "Output %u: test %s", ch + 1, value < 0 ? "released" : "for 30 s");
    app_outputs_kick();
    return ESP_OK;
}

uint8_t app_outputs_data(void)
{
    uint8_t best = OUTPUT_DATA_NONE;
    for (int k = 0; k < OUTPUT_UNIVERSES_MAX; k++) {
        if (s_data[k] == OUTPUT_DATA_LIVE) return OUTPUT_DATA_LIVE;
        if (s_data[k] == OUTPUT_DATA_LOST) best = OUTPUT_DATA_LOST;
    }
    return best;
}

void app_outputs_hold(bool hold)
{
    s_hold = hold;
    if (hold) {
        outputs_safe();
        ESP_LOGW(TAG, "Firmware update: outputs off until the restart");
    } else {
        ESP_LOGW(TAG, "Firmware update failed: outputs follow the data again");
        app_outputs_kick();
    }
}

uint16_t app_outputs_footprint(void)
{
    return s_footprint;
}

uint16_t app_outputs_footprint_of(const config_t *c)
{
    output_engine_config_t cfg = c->outputs.engine;
    cfg.count = outputs_count();
    fit_kinds(&cfg);
    return output_patch_footprint(&cfg);
}

static const char *data_name(uint8_t d)
{
    return d == OUTPUT_DATA_LIVE ? "live" : d == OUTPUT_DATA_LOST ? "lost" : "none";
}

cJSON *app_outputs_status_json(void)
{
    cJSON *o = cJSON_CreateObject();
    if (!o) return NULL;
    const char *why = NULL;
    bool ok = outputs_ok(&why);
    cJSON_AddBoolToObject(o, "ok", ok);
    if (!ok && why) cJSON_AddStringToObject(o, "problem", why);
    cJSON_AddNumberToObject(o, "count", outputs_count());
    cJSON_AddNumberToObject(o, "footprint", s_footprint);
    cJSON_AddBoolToObject(o, "update_hold", s_hold);
    cJSON *us = cJSON_AddArrayToObject(o, "universes");
    for (int k = 0; us && k < OUTPUT_UNIVERSES_MAX; k++) {
        cJSON *u = cJSON_CreateObject();
        if (!u) break;
        cJSON_AddBoolToObject(u, "enabled", g_app.out_route[k].enabled);
        cJSON_AddStringToObject(u, "data", data_name(s_data[k]));
        cJSON_AddItemToArray(us, u);
    }
    if (!s_lock) return o;
    static const char *const whys[] = {"no data", "data", "loss", "test", "all off"};
    cJSON *chs = cJSON_AddArrayToObject(o, "channels");
    xSemaphoreTake(s_lock, portMAX_DELAY);
    cJSON_AddBoolToObject(o, "all_off", s_eng.all_off);
    for (int i = 0; chs && i < s_eng.cfg.count; i++) {
        output_status_t st;
        output_engine_status(&s_eng, (uint8_t)i, &st);
        cJSON *x = cJSON_CreateObject();
        if (!x) break;
        cJSON_AddStringToObject(x, "kind", output_kind_name(s_eng.cfg.ch[i].kind));
        cJSON_AddStringToObject(x, "driver", outputs_driver_name((uint8_t)i));
        cJSON *ks = cJSON_AddArrayToObject(x, "kinds");     /* what the driver can do */
        for (uint8_t k = 0; ks && k <= OUTPUT_KIND_LAST; k++) {
            if (outputs_kinds((uint8_t)i) & OUTPUT_KIND_BIT(k)) {
                cJSON_AddItemToArray(ks, cJSON_CreateString(output_kind_name(k)));
            }
        }
        cJSON_AddNumberToObject(x, "value", st.value);
        cJSON_AddNumberToObject(x, "target", st.target);
        cJSON_AddStringToObject(x, "why", st.why <= OUTPUT_WHY_ALL_OFF ? whys[st.why] : "?");
        cJSON_AddNumberToObject(x, "test", st.test);
        cJSON_AddNumberToObject(x, "test_left_ms", st.test_left_ms);
        cJSON_AddNumberToObject(x, "universe", s_patch[i].universe);
        cJSON_AddNumberToObject(x, "address", s_patch[i].address);
        if (s_patch[i].universe) {
            cJSON_AddNumberToObject(x, "level", s_levels[s_patch[i].universe - 1][s_patch[i].address - 1]);
        }
        cJSON_AddItemToArray(chs, x);
    }
    xSemaphoreGive(s_lock);
    return o;
}
