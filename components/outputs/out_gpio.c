/**
 * @file out_gpio.c
 * @brief Output driver "gpio": one GPIO per switch channel (relay boards)
 *
 * The off level is written to the output register before the pin becomes an
 * output, so a relay never pulses on at start-up. Active-low boards (most
 * relay modules with optocouplers) also get the pull-up while the pin is
 * still an input. panic_safe() writes the registers straight from IRAM.
 */
#include <stdlib.h>
#include <string.h>
#include "driver/gpio.h"
#include "hal/gpio_ll.h"
#include "soc/gpio_struct.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "output_driver.h"

static const char *TAG = "out_gpio";

typedef struct {
    uint8_t count;
    uint8_t off_level;
    int8_t pin[BOARD_OUTPUTS_MAX];
} gpio_state_t;

static esp_err_t gpio_init(output_group_t *g)
{
    /* Internal RAM: panic_safe() reads it with the flash cache possibly off */
    gpio_state_t *st = heap_caps_calloc(1, sizeof(*st), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!st) return ESP_ERR_NO_MEM;
    st->count = g->hw->count;
    st->off_level = g->hw->active_low ? 1 : 0;
    for (int i = 0; i < BOARD_OUTPUTS_MAX; i++) st->pin[i] = -1;

    esp_err_t err = ESP_OK;
    for (int i = 0; i < st->count; i++) {
        int pin = g->hw->pin[i];
        if (pin < 0 || !GPIO_IS_VALID_OUTPUT_GPIO(pin)) {
            snprintf(g->problem, sizeof(g->problem), "output %d: GPIO%d can't be an output", g->first + i + 1, pin);
            err = ESP_ERR_INVALID_ARG;
            continue;
        }
        if (board_pin_claim(pin, "outputs") != ESP_OK) {
            snprintf(g->problem, sizeof(g->problem), "output %d: GPIO%d is in use", g->first + i + 1, pin);
            err = ESP_ERR_INVALID_STATE;
            continue;
        }
        /* off first, then output: no glitch on */
        gpio_reset_pin(pin);
        gpio_set_pull_mode(pin, g->hw->active_low ? GPIO_PULLUP_ONLY : GPIO_PULLDOWN_ONLY);
        gpio_set_level(pin, st->off_level);
        gpio_set_direction(pin, GPIO_MODE_OUTPUT);
        gpio_set_level(pin, st->off_level);
        st->pin[i] = (int8_t)pin;
    }
    g->state = st;
    ESP_LOGI(TAG, "%u outputs on GPIO, active %s%s", st->count, g->hw->active_low ? "low" : "high",
             err == ESP_OK ? "" : " (some failed)");
    return err;
}

static esp_err_t gpio_write(output_group_t *g, const uint16_t *values)
{
    gpio_state_t *st = g->state;
    if (!st) return ESP_ERR_INVALID_STATE;
    for (int i = 0; i < st->count; i++) {
        if (st->pin[i] < 0) continue;
        uint32_t on = values[i] ? 1 : 0;
        gpio_set_level(st->pin[i], on ? !st->off_level : st->off_level);
    }
    return ESP_OK;
}

static void gpio_safe(output_group_t *g)
{
    gpio_state_t *st = g->state;
    if (!st) return;
    for (int i = 0; i < st->count; i++) {
        if (st->pin[i] >= 0) gpio_set_level(st->pin[i], st->off_level);
    }
}

static void IRAM_ATTR gpio_panic_safe(output_group_t *g)
{
    gpio_state_t *st = g->state;
    if (!st) return;
    for (int i = 0; i < st->count; i++) {
        if (st->pin[i] >= 0) gpio_ll_set_level(&GPIO, (uint32_t)st->pin[i], st->off_level);
    }
}

const output_driver_t out_gpio_driver = {
    .name = "gpio",
    .id = BOARD_RELAY_GPIO,
    .kinds = OUTPUT_KIND_BIT(OUTPUT_KIND_SWITCH),
    .init = gpio_init,
    .write = gpio_write,
    .safe = gpio_safe,
    .panic_safe = gpio_panic_safe,
    .health = NULL,
};
