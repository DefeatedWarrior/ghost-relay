/* The board's hardware description (components/board/board_hw.c): every pin
 * the board uses can be claimed once, none is reserved, and the registry
 * refuses clashes. Built once per board (test_boards: esp32-devkitc,
 * test_boards_relay8: relay8-pico). */
#include "board_hw.h"
#include "test.h"

static void claim_all(int *count)
{
    const board_hw_t *h = board_hw();
    *count = 0;
#define C(pin, who) do { if ((pin) >= 0) { CHECK_EQ(board_pin_claim((pin), (who)), ESP_OK); (*count)++; } } while (0)
    for (int i = 0; i < h->dmx_port_count; i++) {
        C(h->dmx[i].tx, "dmx"); C(h->dmx[i].rx, "dmx"); C(h->dmx[i].dir, "dmx");
        C(h->dmx[i].bias, "dmx"); C(h->dmx[i].led, "port led");
    }
    for (int g = 0; g < h->output_group_count; g++) {
        for (int i = 0; i < h->output[g].count; i++) C(h->output[g].pin[i], "outputs");
    }
    C(h->status_led, "status led");
    C(h->reset_button, "button");
    if (h->eth.fitted) {
        C(h->eth.sck, "eth"); C(h->eth.mosi, "eth"); C(h->eth.miso, "eth");
        C(h->eth.cs, "eth"); C(h->eth.irq, "eth"); C(h->eth.rst, "eth");
    }
#undef C
}

static void test_no_pin_used_twice(void)
{
    board_pin_reset();
    /* every pin claimed under one owner name: a pin used twice would pass,
     * so count distinct owners per pin instead */
    const board_hw_t *h = board_hw();
    int seen[BOARD_GPIO_MAX] = {0};
    int pins[64], n = 0;
    for (int i = 0; i < h->dmx_port_count; i++) {
        pins[n++] = h->dmx[i].tx; pins[n++] = h->dmx[i].rx; pins[n++] = h->dmx[i].dir;
        pins[n++] = h->dmx[i].bias; pins[n++] = h->dmx[i].led;
    }
    for (int g = 0; g < h->output_group_count; g++)
        for (int i = 0; i < h->output[g].count; i++) pins[n++] = h->output[g].pin[i];
    pins[n++] = h->status_led;
    pins[n++] = h->reset_button;
    if (h->eth.fitted) {
        pins[n++] = h->eth.sck; pins[n++] = h->eth.mosi; pins[n++] = h->eth.miso;
        pins[n++] = h->eth.cs; pins[n++] = h->eth.irq; pins[n++] = h->eth.rst;
    }
    for (int i = 0; i < n; i++) {
        if (pins[i] < 0) continue;
        CHECK(pins[i] < BOARD_GPIO_MAX);
        if (seen[pins[i]]) fprintf(stderr, "  GPIO%d used twice\n", pins[i]);
        CHECK(!seen[pins[i]]);
        seen[pins[i]] = 1;
        CHECK(!(h->reserved & BOARD_PIN(pins[i])));
    }
    int count;
    claim_all(&count);
    CHECK(count > 0);
}

static void test_registry_refuses(void)
{
    board_pin_reset();
    const board_hw_t *h = board_hw();
    CHECK_EQ(board_pin_claim(h->status_led, "a"), ESP_OK);
    CHECK_EQ(board_pin_claim(h->status_led, "a"), ESP_OK);          /* same owner again */
    CHECK_EQ(board_pin_claim(h->status_led, "b"), ESP_ERR_INVALID_STATE);
    CHECK(board_pin_problem() != NULL);
    CHECK(strstr(board_pin_problem(), "already used by a") != NULL);
    CHECK_STR(board_pin_owner(h->status_led), "a");
    board_pin_release("a");
    CHECK(board_pin_owner(h->status_led) == NULL);
    CHECK_EQ(board_pin_claim(h->status_led, "b"), ESP_OK);
    CHECK_EQ(board_pin_claim(-1, "x"), ESP_OK);
    CHECK_EQ(board_pin_claim(60, "x"), ESP_ERR_INVALID_STATE);
    CHECK_EQ(board_pin_claim(1, "x"), ESP_ERR_INVALID_STATE);        /* console */
    CHECK_EQ(board_pin_claim(6, "x"), ESP_ERR_INVALID_STATE);        /* flash */
}

#if CONFIG_BOARD_RELAY8_PICO
static void test_relay8_pico(void)
{
    const board_hw_t *h = board_hw();
    CHECK_EQ(h->dmx_port_count, 1);
    CHECK_EQ(board_output_count(), 8);
    CHECK(h->output[0].active_low);
    static const int8_t want[8] = {9, 10, 5, 18, 23, 19, 22, 21};
    for (int i = 0; i < 8; i++) CHECK_EQ(h->output[0].pin[i], want[i]);
    CHECK(!h->eth.fitted);
    /* the passive-thru port never sends DMX frames */
    CHECK(board_port_mode_allowed(1, BOARD_MODE_RDM_RESPONDER));
    CHECK(board_port_mode_allowed(1, BOARD_MODE_INPUT));
    CHECK(board_port_mode_allowed(1, BOARD_MODE_DISABLED));
    CHECK(!board_port_mode_allowed(1, BOARD_MODE_OUTPUT));
    CHECK(!board_port_mode_allowed(1, BOARD_MODE_RDM_MASTER));
    CHECK_EQ(h->dmx[0].default_mode, BOARD_MODE_RDM_RESPONDER);
    /* PICO-D4 flash pins, not the WROOM's */
    CHECK(h->reserved & BOARD_PIN(16));
    CHECK(h->reserved & BOARD_PIN(17));
    CHECK(!(h->reserved & BOARD_PIN(9)));
    CHECK(!(h->reserved & BOARD_PIN(10)));
    CHECK(h->strap & BOARD_PIN(5));
}
#else
static void test_devkitc(void)
{
    CHECK_EQ(board_output_count(), 0);
    /* Ghost Relay never sends DMX, whatever the board file allows */
    for (int p = 1; p <= 2; p++) {
        CHECK(!board_port_mode_allowed(p, BOARD_MODE_OUTPUT));
        CHECK(!board_port_mode_allowed(p, BOARD_MODE_RDM_MASTER));
        CHECK(board_port_mode_allowed(p, BOARD_MODE_INPUT));
    }
    CHECK(!board_port_mode_allowed(3, BOARD_MODE_INPUT));
    CHECK_EQ(board_hw()->dmx[0].default_mode, BOARD_MODE_RDM_RESPONDER);
}
#endif

int main(void)
{
    RUN(test_no_pin_used_twice);
    RUN(test_registry_refuses);
#if CONFIG_BOARD_RELAY8_PICO
    RUN(test_relay8_pico);
#else
    RUN(test_devkitc);
#endif
    return test_summary();
}
