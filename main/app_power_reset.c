/*
 * Factory reset without a button (Will, 29 November 2026): five quick
 * power-ups in a row reset the settings. docs/DESIGN.md, Stage 1, item 11.
 *
 * A power-up counts when the power was really gone: RTC memory lost its
 * marker (a crash, watchdog, software or brown-out reset that keeps RTC
 * memory clears the count instead, so a sagging supply that keeps resetting
 * the chip never wipes the settings). Running POWER_QUICK_US clears it too.
 * The count is kept in NVS. The outputs are already off when this runs
 * (outputs_init() comes first) and stay off through the reset.
 */
#include <stdint.h>
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "nvs.h"
#include "config_manager.h"
#include "app.h"

static const char *TAG = "main";

#define POWER_RESET_COUNT   5
#define POWER_QUICK_US      (3LL * 1000 * 1000)
#define POWER_MAGIC         0x47525057u          /* "GRPW" */
#define POWER_NVS_NS        "ghostrelay"
#define POWER_NVS_KEY       "pwr_ups"

static RTC_NOINIT_ATTR uint32_t s_rtc_marker;
static uint8_t s_count;
static bool s_done;

static void store(uint8_t n)
{
    nvs_handle_t h;
    if (nvs_open(POWER_NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    if (nvs_set_u8(h, POWER_NVS_KEY, n) == ESP_OK) nvs_commit(h);
    nvs_close(h);
}

void app_power_reset_begin(void)
{
    bool power_was_off = s_rtc_marker != POWER_MAGIC;
    s_rtc_marker = POWER_MAGIC;
    uint8_t n = 0;
    nvs_handle_t h;
    if (nvs_open(POWER_NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u8(h, POWER_NVS_KEY, &n);
        nvs_close(h);
    }
    n = power_was_off ? (uint8_t)(n < UINT8_MAX ? n + 1 : n) : 0;
    if (n >= POWER_RESET_COUNT) {
        ESP_LOGW(TAG, "%u quick power-ups in a row: factory reset", (unsigned)n);
        store(0);
        config_reset_to_defaults();
        esp_restart();
    }
    store(n);
    s_count = n;
    if (n >= 2) {
        ESP_LOGW(TAG, "Quick power-up %u of %u: %u more in a row reset the settings", (unsigned)n,
                 (unsigned)POWER_RESET_COUNT, (unsigned)(POWER_RESET_COUNT - n));
    }
}

void app_power_reset_tick(void)
{
    if (s_done || esp_timer_get_time() < POWER_QUICK_US) return;
    s_done = true;
    if (s_count) {
        store(0);
        s_count = 0;
        app_update_indicator();
    }
}

uint8_t app_power_reset_count(void)
{
    return s_count;
}
