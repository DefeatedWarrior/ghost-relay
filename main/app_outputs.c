/*
 * The output task: the output universe (merge engine) -> patch -> output engine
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
static uint16_t s_patch[OUTPUT_MAX];      /* address per channel, 0 = not patched */
static uint8_t s_data;                    /* output_data_t of the output universe */
static uint8_t s_levels[512];
static SemaphoreHandle_t s_lock;
static TaskHandle_t s_task;
static uint16_t s_footprint;
static volatile bool s_hold;     /* firmware update: everything off until restart */
static uint16_t s_last[OUTPUT_MAX];       /* values last stepped, for the switch log */

static inline uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

void app_outputs_kick(void)
{
    TaskHandle_t t = s_task;
    if (t) xTaskNotifyGive(t);
}

/* "DMX in 200, Art-Net 10.2.70.58 0": what each source in the output sends
 * on @p address, so the log says which one switched a relay */
static void describe_sources(uint16_t address, char *buf, size_t len)
{
    merge_slot_source_t src[4];
    uint8_t n = merge_engine_slot_sources(MERGE_SLOT_OUT, address, src, 4);
    size_t at = 0;
    buf[0] = 0;
    for (uint8_t k = 0; k < n && at < len; k++) {
        uint32_t ip = src[k].source_ip;
        int w;
        if (src[k].protocol == SOURCE_PROTOCOL_DMX_IN) {
            w = snprintf(buf + at, len - at, "%sDMX in %u", k ? ", " : "", src[k].level);
        } else {
            w = snprintf(buf + at, len - at, "%s%s %u.%u.%u.%u %u", k ? ", " : "",
                         src[k].protocol == SOURCE_PROTOCOL_SACN ? "sACN" : "Art-Net",
                         (unsigned)(ip & 0xFF), (unsigned)((ip >> 8) & 0xFF),
                         (unsigned)((ip >> 16) & 0xFF), (unsigned)((ip >> 24) & 0xFF), src[k].level);
        }
        if (w < 0) break;
        at += (size_t)w;
    }
}

/* One line for each relay that switched, with why and, for DMX, the level
 * and which source sent it */
static void log_switches(const uint16_t *values, const uint8_t *why)
{
    for (int i = 0; i < s_eng.cfg.count; i++) {
        if (values[i] == s_last[i]) continue;
        s_last[i] = values[i];
        if (s_eng.cfg.ch[i].kind != OUTPUT_KIND_SWITCH) continue;
        const char *state = values[i] ? "on" : "off";
        uint16_t a = s_patch[i];
        if (why[i] == OUTPUT_WHY_DATA && a) {
            char src[96];
            describe_sources(a, src, sizeof(src));
            ESP_LOGI(TAG, "Relay %d %s: level %u at address %u (%s)", i + 1, state,
                     s_levels[a - 1], a, src[0] ? src : "no source");
        } else {
            static const char *const whys[] = {"no data", "DMX", "DMX lost", "test", "all off"};
            ESP_LOGI(TAG, "Relay %d %s: %s", i + 1, state,
                     why[i] <= OUTPUT_WHY_ALL_OFF ? whys[why[i]] : "?");
        }
    }
}

/* Read the output universe, then step the engine */
static void step(bool force_write)
{
    if (!g_app.out.enabled || merge_engine_get_output(MERGE_SLOT_OUT, s_levels) != ESP_OK) {
        s_data = OUTPUT_DATA_NONE;
    } else {
        s_data = merge_engine_is_output_active(MERGE_SLOT_OUT) ? OUTPUT_DATA_LIVE
               : merge_engine_in_failsafe(MERGE_SLOT_OUT)     ? OUTPUT_DATA_LOST
                                                              : OUTPUT_DATA_NONE;
    }

    output_input_t in[OUTPUT_MAX];
    memset(in, 0, sizeof(in));
    for (int i = 0; i < s_eng.cfg.count; i++) {
        uint16_t a = s_patch[i];
        if (!a) continue;
        in[i].data = s_data;
        in[i].level = s_levels[a - 1];
        in[i].fine = a < 512 ? s_levels[a] : 0;
    }

    uint16_t values[OUTPUT_MAX];
    uint8_t why[OUTPUT_MAX] = {0};
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool changed = output_engine_step(&s_eng, in, now_ms(), values);
    for (int i = 0; changed && i < s_eng.cfg.count; i++) why[i] = s_eng.c[i].why;
    xSemaphoreGive(s_lock);
    if (changed) log_switches(values, why);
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
    ESP_LOGI(TAG, "%u outputs follow the output universe", cfg.count);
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
    return s_data;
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
    cJSON_AddStringToObject(o, "data", data_name(s_data));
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
        cJSON_AddNumberToObject(x, "address", s_patch[i]);
        if (s_patch[i]) cJSON_AddNumberToObject(x, "level", s_levels[s_patch[i] - 1]);
        cJSON_AddItemToArray(chs, x);
    }
    xSemaphoreGive(s_lock);
    return o;
}
