/**
 * @file dmx_handler.c
 * @brief DMX512 receive ports for Ghost Relay — see dmx_handler.h
 *
 * A port is off, a DMX input or an RDM responder. Ghost Relay never sends
 * DMX (the strip-down, docs/DESIGN.md): the RDM responder's replies are
 * the only bytes it puts on the line, and the driver refuses every other
 * mode (dmx_handler_configure_port(), next to config_sanitize() and the
 * board's mode list).
 *
 * Each running port has one input task on the DMX core. It forwards level
 * frames to the rx callback, answers RDM requests in responder mode, keeps
 * the input analyser and reports signal loss. data_mutex guards the 512-slot
 * buffer and the analyser; the task stops cooperatively (run flag + in_done)
 * and is never deleted from outside.
 */

#include "dmx_handler.h"
#include "dmx_glitch.h"
#include "esp_dmx.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_task_wdt.h"
#include "driver/gpio.h"
#include "board_hw.h"
#include "esp_app_desc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "rdm/responder.h"
#include "dmx/include/parameter.h"          /* dmx_parameter_commit() */
#include "rdm/include/driver.h"             /* rdm_uid_get() */
#include "rdm/include/uid.h"

static const char *TAG = "dmx_handler";

/* Port pins and UARTs: the hardware description (board_hw.h) */
#define HW_PORT(i) (&board_hw()->dmx[(i)])

/* Input tasks run the forwarding path too (merging into the outputs, loss
 * callbacks and their logging), next to two frame buffers: 4 KB left under
 * 900 bytes free on the S3 */
#define DMX_IN_STACK_SIZE     6144
#define DMX_TASK_PRIORITY     12          /* above network rx (6) */
#define DMX_TASK_CORE         BOARD_CORE_DMX   /* board.h: 1, or 0 on single-core chips */

/* The task that installs a port's driver, see install_on_dmx_core() */
#define DMX_INSTALL_STACK_SIZE 6144
#define DMX_INSTALL_PRIORITY  6

#define DMX_RX_POLL_MS        200
#define RDM_SAVE_MS           2000        /* responder: save what RDM set this often */
#define DMX_TASK_STOP_MS      1500

typedef struct {
    uint8_t port_num;
    dmx_port_t dmx_num;
    int tx_pin, rx_pin, dir_pin;

    dmx_mode_t mode;
    bool is_configured;
    volatile bool is_active;
    volatile bool run;
    bool driver_installed;

    SemaphoreHandle_t data_mutex;
    SemaphoreHandle_t in_done;
    TaskHandle_t in_task;

    uint8_t buffer[DMX_CHANNEL_COUNT];
    dmx_port_stats_t stats;
    dmx_glitch_t glitch;            /* input glitch filter (input task only) */

    dmx_input_analysis_t an;        /* input analyser (data_mutex) */
    uint32_t an_win_start;
    uint16_t an_win_frames, an_win_packets;
    uint32_t an_last_frame_ms;

    bool identify;
    bool pins_ok;                   /* every pin claimed in the registry */

    dmx_rx_callback_t rx_cb;
    void *rx_ctx;
    dmx_loss_callback_t loss_cb;
    void *loss_ctx;
    dmx_identify_callback_t ident_cb;
    void *ident_ctx;
} port_t;

static struct {
    bool initialized;
    SemaphoreHandle_t state_mutex;
    port_t ports[DMX_PORT_MAX];
} s_dmx;

static port_t *get_port(uint8_t port)
{
    if (!s_dmx.initialized || port < 1 || port > DMX_PORT_MAX) {
        return NULL;
    }
    return &s_dmx.ports[port - 1];
}

static inline uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

// ============================================================================
// Driver install / tasks
// ============================================================================

static dmx_responder_info_t s_responder;
static bool s_responder_set;

void dmx_handler_set_responder_info(const dmx_responder_info_t *info)
{
    s_responder_set = info != NULL;
    if (info) {
        s_responder = *info;
        s_responder.description[sizeof(s_responder.description) - 1] = '\0';
    }
}

/* "Ghost Relay 0.1.0": the driver keeps the pointer */
static char s_version_label[33];

static esp_err_t install_driver(port_t *p)
{
    dmx_config_t config = DMX_CONFIG_DEFAULT;
    bool relay = s_responder_set && p->mode == DMX_MODE_RDM_RESPONDER;
    config.product_category = relay ? s_responder.product_category : RDM_PRODUCT_CATEGORY_DATA;
    if (!s_version_label[0]) {
        /* RDM labels are at most 32 characters: a long version is cut */
        static const char prefix[] = "Ghost Relay ";
        const char *v = esp_app_get_description()->version;
        size_t n = strnlen(v, sizeof(s_version_label) - sizeof(prefix));
        memcpy(s_version_label, prefix, sizeof(prefix) - 1);
        memcpy(s_version_label + sizeof(prefix) - 1, v, n);
        s_version_label[sizeof(prefix) - 1 + n] = '\0';
    }
    config.software_version_label = s_version_label;

    /* A personality is needed for RDM responder mode (DMX_START_ADDRESS etc.) */
    dmx_personality_t personalities[] = {
        {512, "Full universe"},
    };
    if (relay) {
        personalities[0].footprint = s_responder.footprint;
        memcpy(personalities[0].description, s_responder.description, sizeof(personalities[0].description));
    }
    int personality_count = (p->mode == DMX_MODE_RDM_RESPONDER) ? 1 : 0;

    if (!dmx_driver_install(p->dmx_num, &config,
                            personality_count ? personalities : NULL,
                            personality_count)) {
        ESP_LOGE(TAG, "Port %u: dmx_driver_install failed", p->port_num);
        return ESP_FAIL;
    }
    if (!dmx_set_pin(p->dmx_num, p->tx_pin, p->rx_pin, p->dir_pin)) {
        ESP_LOGE(TAG, "Port %u: dmx_set_pin failed", p->port_num);
        dmx_driver_delete(p->dmx_num);
        return ESP_FAIL;
    }
    p->driver_installed = true;
    if (relay && s_responder.start_address >= 1 && dmx_get_start_address(p->dmx_num) != s_responder.start_address) {
        dmx_set_start_address(p->dmx_num, s_responder.start_address);
    }
    const rdm_uid_t *uid = rdm_uid_get(p->dmx_num);
    if (uid) {
        ESP_LOGI(TAG, "Port %u: driver installed (UART%d, UID " UIDSTR ")",
                 p->port_num, (int)p->dmx_num, UID2STR(*uid));
    }
    return ESP_OK;
}

static bool uninstall_driver(port_t *p)
{
    if (!p->driver_installed) return true;
    /* It refuses while a task is inside it, which is over within a packet */
    for (int i = 0; i < 10; i++) {
        if (!dmx_driver_is_installed(p->dmx_num) ||
            dmx_driver_delete(p->dmx_num)) {
            p->driver_installed = false;
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    ESP_LOGE(TAG, "Port %u: the driver is busy and wasn't removed", p->port_num);
    return false;
}

typedef struct {
    port_t *p;
    esp_err_t err;
    SemaphoreHandle_t done;
} install_job_t;

static void install_task(void *arg)
{
    install_job_t *job = (install_job_t *)arg;
    job->err = install_driver(job->p);
    xSemaphoreGive(job->done);
    vTaskDelete(NULL);
}

/*
 * ESP-IDF puts an interrupt on the core that asks for it. Ports are started
 * from the network side, which put the DMX timer and UART interrupts on the
 * Wi-Fi core, so install from a task pinned to the DMX core. (Checking the
 * caller's core wouldn't do: one that isn't pinned can move half-way.)
 */
static esp_err_t install_on_dmx_core(port_t *p)
{
    install_job_t job = {.p = p, .err = ESP_FAIL, .done = xSemaphoreCreateBinary()};
    if (job.done) {
        if (xTaskCreatePinnedToCore(install_task, "dmx_install", DMX_INSTALL_STACK_SIZE, &job,
                                    DMX_INSTALL_PRIORITY, NULL, DMX_TASK_CORE) == pdPASS) {
            xSemaphoreTake(job.done, portMAX_DELAY);
            vSemaphoreDelete(job.done);
            return job.err;
        }
        vSemaphoreDelete(job.done);
    }
    ESP_LOGW(TAG, "Port %u: no memory for the install task, interrupts stay on this core",
             p->port_num);
    return install_driver(p);
}

// ---------------------------------------------------------------------------
// Input analyser (runs in the input task)
// ---------------------------------------------------------------------------

static void analysis_clear(port_t *p)
{
    memset(&p->an, 0, sizeof(p->an));
    p->an_win_start = now_ms();
    p->an_win_frames = p->an_win_packets = 0;
    p->an_last_frame_ms = 0;
}

/* Close the 1 s rate window */
static void analysis_window(port_t *p, uint32_t t)
{
    uint32_t el = t - p->an_win_start;
    if (el < 1000) return;
    xSemaphoreTake(p->data_mutex, portMAX_DELAY);
    p->an.refresh_hz = (uint16_t)((p->an_win_frames * 1000u + el / 2) / el);
    p->an.packets_per_s = (uint16_t)((p->an_win_packets * 1000u + el / 2) / el);
    xSemaphoreGive(p->data_mutex);
    p->an_win_frames = p->an_win_packets = 0;
    p->an_win_start = t;
}

static void analysis_packet(port_t *p, const dmx_packet_t *pkt)
{
    xSemaphoreTake(p->data_mutex, portMAX_DELAY);
    p->an_win_packets++;
    switch (pkt->err) {
    case DMX_ERR_IMPROPER_SLOT:    p->an.err_framing++; break;
    case DMX_ERR_UART_OVERFLOW:    p->an.err_overflow++; break;
    case DMX_ERR_NOT_ENOUGH_SLOTS: p->an.err_short++; break;
    default: break;
    }
    if (pkt->is_rdm) {
        p->an.rdm_packets++;
    } else if (pkt->err == DMX_OK && pkt->sc > 0x00 && pkt->sc <= 0xFF) {
        p->an.alt_start_codes++;
        p->an.last_alt_start_code = (uint8_t)pkt->sc;
    }
    xSemaphoreGive(p->data_mutex);
}

static void analysis_frame(port_t *p, uint16_t slots, uint32_t t)
{
    xSemaphoreTake(p->data_mutex, portMAX_DELAY);
    p->an_win_frames++;
    p->an.frames++;
    p->an.slots_last = slots;
    if (p->an.slots_min == 0 || slots < p->an.slots_min) p->an.slots_min = slots;
    if (slots > p->an.slots_max) p->an.slots_max = slots;
    if (p->an_last_frame_ms) {
        uint32_t iv = t - p->an_last_frame_ms;
        if (iv < DMX_INPUT_LOSS_MS) {   /* ignore gaps from signal loss */
            if (p->an.interval_min_ms == 0 || iv < p->an.interval_min_ms) p->an.interval_min_ms = iv;
            if (iv > p->an.interval_max_ms) p->an.interval_max_ms = iv;
        }
    }
    p->an_last_frame_ms = t;
    xSemaphoreGive(p->data_mutex);
}

static void input_task(void *arg)
{
    port_t *p = (port_t *)arg;
    uint8_t frame[DMX_FRAME_SIZE];
    uint8_t slots_buf[DMX_CHANNEL_COUNT];   /* the last frame forwarded */
    uint32_t last_seq = 0;   /* the driver's number of the last frame used */
    bool holding = false;    /* slots_buf holds a frame from the current signal */
    uint32_t saved_ms = now_ms();
    memset(slots_buf, 0, sizeof(slots_buf));

    ESP_LOGI(TAG, "Port %u: input task running (%s)", p->port_num,
             p->mode == DMX_MODE_RDM_RESPONDER ? "RDM responder" : "DMX input");
    esp_task_wdt_add(NULL);
    p->an_win_start = now_ms();

    while (p->run) {
        esp_task_wdt_reset();

        dmx_packet_t pkt = { .err = DMX_ERR_TIMEOUT };
        size_t size = dmx_receive(p->dmx_num, &pkt, pdMS_TO_TICKS(DMX_RX_POLL_MS));
        /* Level frames come from the copy the driver's interrupt saves as
         * each frame ends, not from what dmx_receive() reports: the next
         * frame, or a stray break, starts overwriting the driver's buffer
         * well under a millisecond later, so by the time this task looks
         * that buffer can hold a mix of two frames, or nothing (a break
         * right after a frame made dmx_receive() report it as empty) */
        uint32_t seq = 0;
        size_t frame_len = dmx_read_received(p->dmx_num, frame, DMX_FRAME_SIZE, &seq);
        bool fresh = seq != 0 && seq != last_seq && frame_len >= 2;
        uint32_t t = now_ms();
        analysis_window(p, t);

        /* size is 0 when the next break got in first, which is always so
         * for a frame cut short: count those by the frame that was saved */
        if (size > 0 || (fresh && pkt.err != DMX_ERR_TIMEOUT)) {
            analysis_packet(p, &pkt);
        }
        if (size > 0) {
            if (pkt.is_rdm) {
                if (p->mode == DMX_MODE_RDM_RESPONDER && pkt.err == DMX_OK) {
                    rdm_send_response(p->dmx_num);
                    p->stats.rdm_responder_requests++;
                    bool ident = false;
                    if (rdm_get_identify_device(p->dmx_num, &ident) && ident != p->identify) {
                        p->identify = ident;
                        ESP_LOGI(TAG, "Port %u: RDM identify %s", p->port_num, ident ? "ON" : "OFF");
                        dmx_identify_callback_t icb = p->ident_cb;
                        if (icb) icb(p->port_num, ident, p->ident_ctx);
                    }
                }
            } else if (pkt.err != DMX_OK && pkt.err != DMX_ERR_NOT_ENOUGH_SLOTS) {
                p->stats.error_count++;
            }
        }
        /* The driver only saves what RDM set when a receive times out, which
         * never happens while DMX keeps arriving */
        if (p->mode == DMX_MODE_RDM_RESPONDER && p->run && t - saved_ms >= RDM_SAVE_MS) {
            saved_ms = t;
            while (dmx_parameter_commit(p->dmx_num)) {
            }
        }

        if (!fresh) {
            if (p->stats.signal_present &&
                (t - p->stats.last_frame_time_ms) > DMX_INPUT_LOSS_MS) {
                p->stats.signal_present = false;
                holding = false;
                ESP_LOGW(TAG, "Port %u: DMX input signal lost", p->port_num);
                dmx_loss_callback_t lcb = p->loss_cb;
                if (lcb) lcb(p->port_num, p->loss_ctx);
            }
            continue;
        }

        if (last_seq != 0 && seq - last_seq > 1) {
            /* more than a frame late: the newer frame replaced the others */
            p->an.dropped_late += seq - last_seq - 1;
        }
        last_seq = seq;
        uint16_t slots = (uint16_t)(frame_len - 1);

        /* Slots a short frame leaves out keep their last level, as fixtures
         * do, so a frame cut short (a glitch, a cable pulled mid-frame)
         * doesn't flash the channels above it to zero. After a signal loss
         * they start from zero, for whatever source comes next. Levels pass
         * the glitch filter: a jump is taken once it has lasted three frames,
         * so one frame changed by noise can't click a relay (dmx_glitch.h). */
        if (!holding) {
            memset(slots_buf, 0, sizeof(slots_buf));
            dmx_glitch_reset(&p->glitch);
        }
        uint16_t glitches = dmx_glitch_filter(&p->glitch, &frame[1], slots, slots_buf);
        holding = true;

        xSemaphoreTake(p->data_mutex, portMAX_DELAY);
        memcpy(p->buffer, slots_buf, DMX_CHANNEL_COUNT);
        xSemaphoreGive(p->data_mutex);

        if (!p->stats.signal_present) {
            ESP_LOGI(TAG, "Port %u: DMX input signal present (%u slots)", p->port_num, slots);
        }
        p->stats.frames_received++;
        p->stats.last_frame_time_ms = t;
        p->stats.last_slot_count = slots;
        p->stats.glitches += glitches;
        p->stats.signal_present = true;
        analysis_frame(p, slots, t);

        dmx_rx_callback_t cb = p->rx_cb;
        if (cb) {
            cb(p->port_num, slots_buf, DMX_CHANNEL_COUNT, p->rx_ctx);
        }
    }

    ESP_LOGI(TAG, "Port %u: input task stopped", p->port_num);
    esp_task_wdt_delete(NULL);
    xSemaphoreGive(p->in_done);
    vTaskDelete(NULL);
}

/*
 * Removing the driver under a running task would crash it, and starting the
 * port again would give the port two tasks: so wait for as long as it takes.
 * Both tasks are on the task watchdog, which restarts the node first if one
 * is really stuck.
 */
static void wait_task_stopped(const port_t *p, SemaphoreHandle_t done, const char *what)
{
    while (xSemaphoreTake(done, pdMS_TO_TICKS(DMX_TASK_STOP_MS)) != pdTRUE) {
        ESP_LOGW(TAG, "Port %u: waiting for the %s task to stop", p->port_num, what);
    }
}

/* Caller holds state_mutex */
static void stop_port_locked(port_t *p)
{
    if (!p->is_active) {
        return;
    }
    p->run = false;
    if (p->in_task) {
        wait_task_stopped(p, p->in_done, "input");
        p->in_task = NULL;
    }
    uninstall_driver(p);
    p->is_active = false;
    p->stats.signal_present = false;
    ESP_LOGI(TAG, "Port %u stopped", p->port_num);
}

// ============================================================================
// Init / configuration
// ============================================================================

esp_err_t dmx_handler_init(void)
{
    if (s_dmx.initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    memset(&s_dmx, 0, sizeof(s_dmx));
    s_dmx.state_mutex = xSemaphoreCreateMutex();
    if (!s_dmx.state_mutex) {
        return ESP_ERR_NO_MEM;
    }

    for (int i = 0; i < DMX_PORT_MAX; i++) {
        port_t *p = &s_dmx.ports[i];
        p->port_num = i + 1;
        const board_dmx_port_t *hw = HW_PORT(i);
        p->dmx_num = (dmx_port_t)hw->uart;
        p->tx_pin = hw->tx;
        p->rx_pin = hw->rx;
        p->dir_pin = hw->dir;
        /* A pin another driver has: the port stays off (configure refuses).
         * The bias pin (boards with a bias switch) stays low: a receiver
         * never biases the line. */
        p->pins_ok = board_pin_claim(hw->tx, "DMX") == ESP_OK &&
                     board_pin_claim(hw->rx, "DMX") == ESP_OK &&
                     board_pin_claim(hw->dir, "DMX") == ESP_OK &&
                     board_pin_claim(hw->bias, "DMX") == ESP_OK;
        p->mode = DMX_MODE_DISABLED;
        p->data_mutex = xSemaphoreCreateMutex();
        p->in_done = xSemaphoreCreateBinary();
        if (!p->data_mutex || !p->in_done) {
            return ESP_ERR_NO_MEM;
        }
        if (hw->bias >= 0 && p->pins_ok) {
            gpio_reset_pin(hw->bias);
            gpio_set_direction(hw->bias, GPIO_MODE_OUTPUT);
            gpio_set_level(hw->bias, 0);
        }
    }

    s_dmx.initialized = true;
    for (int i = 0; i < DMX_PORT_MAX; i++) {
        const board_dmx_port_t *hw = HW_PORT(i);
        ESP_LOGI(TAG, "Port %d: UART%d TX%d RX%d DIR%d", i + 1, hw->uart, hw->tx, hw->rx, hw->dir);
    }
    return ESP_OK;
}

esp_err_t dmx_handler_deinit(void)
{
    if (!s_dmx.initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    for (int i = 0; i < DMX_PORT_MAX; i++) {
        dmx_handler_stop_port(i + 1);
    }
    for (int i = 0; i < DMX_PORT_MAX; i++) {
        port_t *p = &s_dmx.ports[i];
        vSemaphoreDelete(p->data_mutex);
        vSemaphoreDelete(p->in_done);
    }
    vSemaphoreDelete(s_dmx.state_mutex);
    s_dmx.initialized = false;
    return ESP_OK;
}

esp_err_t dmx_handler_configure_port(uint8_t port, const port_config_t *config)
{
    port_t *p = get_port(port);
    if (!p || !config) {
        return ESP_ERR_INVALID_ARG;
    }
    if (config->mode > DMX_MODE_RDM_RESPONDER) {
        return ESP_ERR_INVALID_ARG;
    }
    /* The last line of defence: ports never transmit DMX (relay8-pico's
     * passive thru must not, and no board does); config_sanitize() and the
     * board's mode list already keep to it */
    if (!board_port_mode_allowed(port, config->mode)) {
        ESP_LOGE(TAG, "Port %u: this board does not allow mode %d", port, (int)config->mode);
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (!p->pins_ok && config->mode != DMX_MODE_DISABLED) {
        ESP_LOGE(TAG, "Port %u: its pins are used by something else (%s)", port,
                 board_pin_problem() ? board_pin_problem() : "?");
        return ESP_ERR_INVALID_STATE;
    }

    xSemaphoreTake(s_dmx.state_mutex, portMAX_DELAY);
    stop_port_locked(p);
    p->mode = config->mode;
    p->is_configured = true;
    xSemaphoreTake(p->data_mutex, portMAX_DELAY);
    memset(p->buffer, 0, DMX_CHANNEL_COUNT);
    xSemaphoreGive(p->data_mutex);
    xSemaphoreGive(s_dmx.state_mutex);

    ESP_LOGI(TAG, "Port %u configured: mode %d", port, config->mode);
    return ESP_OK;
}

esp_err_t dmx_handler_start_port(uint8_t port)
{
    port_t *p = get_port(port);
    if (!p) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!p->is_configured) {
        return ESP_ERR_INVALID_STATE;
    }

    xSemaphoreTake(s_dmx.state_mutex, portMAX_DELAY);
    if (p->is_active || p->mode == DMX_MODE_DISABLED) {
        xSemaphoreGive(s_dmx.state_mutex);
        return ESP_OK;
    }

    /* Still there if the last stop couldn't remove it */
    esp_err_t ret = uninstall_driver(p) ? install_on_dmx_core(p) : ESP_ERR_INVALID_STATE;
    if (ret != ESP_OK) {
        xSemaphoreGive(s_dmx.state_mutex);
        return ret;
    }

    xSemaphoreTake(p->in_done, 0);
    p->run = true;
    p->stats.signal_present = false;
    analysis_clear(p);

    char name[16];
    snprintf(name, sizeof(name), "dmx_in_%u", port);
    if (xTaskCreatePinnedToCore(input_task, name, DMX_IN_STACK_SIZE, p,
                                DMX_TASK_PRIORITY, &p->in_task, DMX_TASK_CORE) != pdPASS) {
        p->run = false;
        p->in_task = NULL;
        uninstall_driver(p);
        xSemaphoreGive(s_dmx.state_mutex);
        ESP_LOGE(TAG, "Port %u: task create failed", port);
        return ESP_ERR_NO_MEM;
    }

    p->is_active = true;
    xSemaphoreGive(s_dmx.state_mutex);
    ESP_LOGI(TAG, "Port %u started", port);
    return ESP_OK;
}

esp_err_t dmx_handler_stop_port(uint8_t port)
{
    port_t *p = get_port(port);
    if (!p) {
        return ESP_ERR_INVALID_ARG;
    }
    xSemaphoreTake(s_dmx.state_mutex, portMAX_DELAY);
    stop_port_locked(p);
    xSemaphoreGive(s_dmx.state_mutex);
    return ESP_OK;
}

// ============================================================================
// Status / callbacks
// ============================================================================

esp_err_t dmx_handler_get_analysis(uint8_t port, dmx_input_analysis_t *out)
{
    port_t *p = get_port(port);
    if (!p || !out) return ESP_ERR_INVALID_ARG;
    if (p->mode == DMX_MODE_DISABLED || !p->is_active) return ESP_ERR_INVALID_STATE;
    uint32_t t = now_ms();
    xSemaphoreTake(p->data_mutex, portMAX_DELAY);
    *out = p->an;
    xSemaphoreGive(p->data_mutex);
    /* Rates decay to zero when the signal stops (the window only closes
     * when the input task wakes up) */
    if (!p->stats.signal_present || (t - p->stats.last_frame_time_ms) > DMX_INPUT_LOSS_MS) {
        out->refresh_hz = 0;
        out->packets_per_s = 0;
    }
    return ESP_OK;
}

esp_err_t dmx_handler_get_port_status(uint8_t port, dmx_port_status_t *status)
{
    port_t *p = get_port(port);
    if (!p || !status) return ESP_ERR_INVALID_ARG;
    status->mode = p->mode;
    status->is_active = p->is_active;
    status->stats = p->stats;
    if (p->stats.signal_present && (now_ms() - p->stats.last_frame_time_ms) > DMX_INPUT_LOSS_MS) {
        status->stats.signal_present = false;
    }
    return ESP_OK;
}

esp_err_t dmx_handler_register_rx_callback(uint8_t port, dmx_rx_callback_t callback,
                                           void *user_data)
{
    port_t *p = get_port(port);
    if (!p) return ESP_ERR_INVALID_ARG;
    p->rx_cb = NULL;
    p->rx_ctx = user_data;
    p->rx_cb = callback;
    return ESP_OK;
}

esp_err_t dmx_handler_register_loss_callback(uint8_t port, dmx_loss_callback_t callback,
                                             void *user_data)
{
    port_t *p = get_port(port);
    if (!p) return ESP_ERR_INVALID_ARG;
    p->loss_cb = NULL;
    p->loss_ctx = user_data;
    p->loss_cb = callback;
    return ESP_OK;
}

uint16_t dmx_handler_get_start_address(uint8_t port)
{
    port_t *p = get_port(port);
    if (!p || p->mode != DMX_MODE_RDM_RESPONDER || !p->driver_installed) return 0;
    uint16_t a = dmx_get_start_address(p->dmx_num);
    return a == DMX_START_ADDRESS_NONE ? 0 : a;
}

esp_err_t dmx_handler_set_start_address(uint8_t port, uint16_t address)
{
    port_t *p = get_port(port);
    if (!p || p->mode != DMX_MODE_RDM_RESPONDER || !p->driver_installed) return ESP_ERR_INVALID_STATE;
    if (address < 1 || address > 512) return ESP_ERR_INVALID_ARG;
    return dmx_set_start_address(p->dmx_num, address) ? ESP_OK : ESP_FAIL;
}

esp_err_t dmx_handler_register_identify_callback(uint8_t port,
                                                 dmx_identify_callback_t callback,
                                                 void *user_data)
{
    port_t *p = get_port(port);
    if (!p) return ESP_ERR_INVALID_ARG;
    p->ident_cb = NULL;
    p->ident_ctx = user_data;
    p->ident_cb = callback;
    return ESP_OK;
}
