/**
 * @file board_hw.c
 * @brief board_hw() from the board header, and the pin registry
 */
#include "board_hw.h"
#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#if CONFIG_BOARD_HAS_W5500
#include "hal/spi_types.h"
#endif

static const char *TAG = "board";

static const int8_t k_uart[BOARD_DMX_PORTS]  = BOARD_DMX_UART;
static const int8_t k_tx[BOARD_DMX_PORTS]    = BOARD_DMX_TX_GPIO;
static const int8_t k_rx[BOARD_DMX_PORTS]    = BOARD_DMX_RX_GPIO;
static const int8_t k_dir[BOARD_DMX_PORTS]   = BOARD_DMX_DIR_GPIO;
static const int8_t k_bias[BOARD_DMX_PORTS]  = BOARD_DMX_BIAS_GPIO;
static const int8_t k_led[BOARD_DMX_PORTS]   = BOARD_PORT_LED_GPIO;
static const uint8_t k_modes[BOARD_DMX_PORTS] = BOARD_DMX_MODES;
static const uint8_t k_mode0[BOARD_DMX_PORTS] = BOARD_DMX_DEFAULT_MODE;
static const uint8_t k_send0[BOARD_DMX_PORTS] = BOARD_DMX_DEFAULT_SEND_TO;
static const int8_t k_relay_pins[] = BOARD_RELAY_GPIO_LIST;

_Static_assert(BOARD_RELAY_COUNT == 0 ||
               sizeof(k_relay_pins) / sizeof(k_relay_pins[0]) == BOARD_RELAY_COUNT,
               "BOARD_RELAY_GPIO_LIST needs one pin per relay (BOARD_RELAY_COUNT)");

static board_hw_t s_hw;
static bool s_ready;

static void fill(void)
{
    board_hw_t *h = &s_hw;
    memset(h, 0, sizeof(*h));
    h->name = BOARD_NAME;
    h->id = BOARD_ID;
    h->dmx_port_count = BOARD_DMX_PORTS;
    for (int i = 0; i < BOARD_DMX_PORTS; i++) {
        board_dmx_port_t *d = &h->dmx[i];
        d->uart = k_uart[i];
        d->tx = k_tx[i];
        d->rx = k_rx[i];
        d->dir = k_dir[i];
        d->bias = k_bias[i];
        d->led = k_led[i];
        d->modes = k_modes[i];
        /* a default the port may not run falls back to the first allowed one */
        d->default_mode = (k_modes[i] & BOARD_MODE_BIT(k_mode0[i])) ? k_mode0[i] : BOARD_MODE_DISABLED;
        d->default_send_to = k_send0[i];
    }
    if (BOARD_RELAY_DRIVER != BOARD_RELAY_NONE && BOARD_RELAY_COUNT > 0) {
        board_output_group_t *g = &h->output[h->output_group_count++];
        g->driver = BOARD_RELAY_DRIVER;
        g->count = BOARD_RELAY_COUNT;
        g->active_low = BOARD_RELAY_ACTIVE_LOW;
        for (int i = 0; i < BOARD_OUTPUTS_MAX; i++) {
            g->pin[i] = i < BOARD_RELAY_COUNT ? k_relay_pins[i] : -1;
        }
    }
    h->status_led = BOARD_STATUS_LED_GPIO;
    h->reset_button = BOARD_RESET_BUTTON_GPIO;
#if CONFIG_BOARD_HAS_W5500
    h->eth.fitted = true;
    h->eth.spi_host = (int8_t)BOARD_ETH_SPI_HOST;
    h->eth.sck = BOARD_ETH_SCK_GPIO;
    h->eth.mosi = BOARD_ETH_MOSI_GPIO;
    h->eth.miso = BOARD_ETH_MISO_GPIO;
    h->eth.cs = BOARD_ETH_CS_GPIO;
    h->eth.irq = BOARD_ETH_INT_GPIO;
    h->eth.rst = BOARD_ETH_RST_GPIO;
    h->eth.spi_mhz = BOARD_ETH_SPI_MHZ;
#else
    h->eth.spi_host = h->eth.sck = h->eth.mosi = h->eth.miso = -1;
    h->eth.cs = h->eth.irq = h->eth.rst = -1;
#endif
    h->reserved = BOARD_RESERVED_PINS;
    h->strap = BOARD_STRAP_PINS;
    s_ready = true;
}

const board_hw_t *board_hw(void)
{
    if (!s_ready) fill();   /* first call comes from app_main, before any task */
    return &s_hw;
}

uint8_t board_output_count(void)
{
    const board_hw_t *h = board_hw();
    unsigned n = 0;
    for (int g = 0; g < h->output_group_count; g++) n += h->output[g].count;
    return n > BOARD_OUTPUTS_MAX ? BOARD_OUTPUTS_MAX : (uint8_t)n;
}

bool board_port_mode_allowed(int port, int mode)
{
    const board_hw_t *h = board_hw();
    if (port < 1 || port > h->dmx_port_count || mode < 0 || mode > BOARD_MODE_RDM_RESPONDER) {
        return false;
    }
    return (h->dmx[port - 1].modes & BOARD_MODE_BIT(mode)) != 0;
}

bool board_port_can_output(int port)
{
    return board_port_mode_allowed(port, BOARD_MODE_OUTPUT) ||
           board_port_mode_allowed(port, BOARD_MODE_RDM_MASTER);
}

// ============================================================================
// Pin registry
// ============================================================================

static const char *s_owner[BOARD_GPIO_MAX];
static char s_problem[96];

esp_err_t board_pin_claim(int gpio, const char *owner)
{
    if (gpio < 0) return ESP_OK;
    const board_hw_t *h = board_hw();
    const char *why = NULL;
    if (gpio >= BOARD_GPIO_MAX) {
        why = "does not exist";
    } else if (h->reserved & BOARD_PIN(gpio)) {
        why = "is reserved (flash, PSRAM or console)";
    } else if (s_owner[gpio] && strcmp(s_owner[gpio], owner) != 0) {
        why = "is already used by";
    }
    if (why) {
        snprintf(s_problem, sizeof(s_problem), "GPIO%d for %s: the pin %s%s%s", gpio, owner, why,
                 (gpio < BOARD_GPIO_MAX && s_owner[gpio] && !(h->reserved & BOARD_PIN(gpio))) ? " " : "",
                 (gpio < BOARD_GPIO_MAX && s_owner[gpio] && !(h->reserved & BOARD_PIN(gpio))) ? s_owner[gpio] : "");
        ESP_LOGE(TAG, "%s", s_problem);
        return ESP_ERR_INVALID_STATE;
    }
    if (!s_owner[gpio] && (h->strap & BOARD_PIN(gpio))) {
        ESP_LOGW(TAG, "GPIO%d (%s) is a boot strapping pin", gpio, owner);
    }
    s_owner[gpio] = owner;
    return ESP_OK;
}

void board_pin_release(const char *owner)
{
    for (int i = 0; i < BOARD_GPIO_MAX; i++) {
        if (s_owner[i] && strcmp(s_owner[i], owner) == 0) s_owner[i] = NULL;
    }
}

const char *board_pin_owner(int gpio)
{
    return (gpio >= 0 && gpio < BOARD_GPIO_MAX) ? s_owner[gpio] : NULL;
}

const char *board_pin_problem(void)
{
    return s_problem[0] ? s_problem : NULL;
}

void board_pin_reset(void)
{
    memset(s_owner, 0, sizeof(s_owner));
    s_problem[0] = '\0';
}
