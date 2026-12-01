/* dmx_handler.c on the host: driver installs, stopping a port, the input
 * task (frames, signal loss, RDM identify, saving what RDM set) and the
 * modes it refuses. esp_dmx is faked here (its own tests are test_dmx_rdm.c
 * and test_dmx_rx.c). Includes the .c to run its input task by hand. */
#include "dmx_handler.c"

static void reset(void);
#define TEST_SETUP() reset()
#include "test.h"

#define P1 (&s_dmx.ports[0])

int host_log_enabled;

/* ---- FreeRTOS: one task, and the others run as they are created -------- */

static int64_t T;
static int s_core, s_deadlocks, s_create_fail;
static void (*s_on_timeout)(void);     /* a timed wait on a semaphore ran out */

int64_t esp_timer_get_time(void) { return T; }
TickType_t xTaskGetTickCount(void) { return (TickType_t)(T / 1000); }
void vTaskDelete(TaskHandle_t t) { (void)t; }

static SemaphoreHandle_t sem(int count)
{
    int *s = malloc(sizeof(int));
    *s = count;
    return s;
}
SemaphoreHandle_t xSemaphoreCreateMutex(void) { return sem(1); }
SemaphoreHandle_t xSemaphoreCreateBinary(void) { return sem(0); }
void vSemaphoreDelete(SemaphoreHandle_t s) { free(s); }
BaseType_t xSemaphoreTake(SemaphoreHandle_t s, TickType_t wait)
{
    int *c = s;
    if (*c > 0) {
        --*c;
        return pdTRUE;
    }
    if (wait == portMAX_DELAY) s_deadlocks++;
    else T += (int64_t)wait * 1000;
    if (wait != portMAX_DELAY && s_on_timeout) s_on_timeout();
    return pdFALSE;
}
BaseType_t xSemaphoreGive(SemaphoreHandle_t s)
{
    *(int *)s = 1;
    return pdTRUE;
}

BaseType_t xTaskCreatePinnedToCore(TaskFunction_t fn, const char *name, uint32_t stack, void *arg,
                                   int priority, TaskHandle_t *out, int core)
{
    (void)stack; (void)priority;
    if (s_create_fail && !strncmp(name, "dmx_install", 11)) return pdFALSE;
    if (out) *out = arg;
    if (fn == input_task) return pdPASS;   /* the test runs it */
    int was = s_core;
    s_core = core;
    fn(arg);
    s_core = was;
    return pdPASS;
}

void vTaskDelay(TickType_t ticks) { T += (int64_t)ticks * 1000; }

int gpio_reset_pin(int p) { (void)p; return 0; }
int gpio_set_direction(int p, int m) { (void)p; (void)m; return 0; }
int gpio_set_level(int p, uint32_t v) { (void)p; (void)v; return 0; }

/* ---- esp_dmx ----------------------------------------------------------- */

static struct {
    bool installed[4];
    int install_core, installs, install_fail, delete_refuse;
    int staged, commits, commit_after_delete;
    int rx_left;            /* frames still to arrive */
    int silent_left;        /* then this many empty polls (then the task stops) */
    bool rdm;               /* the frames are RDM requests */
    bool identify;          /* what the responder's IDENTIFY_DEVICE says */
    int responses;
    uint8_t level;          /* slot 1 of every level frame */
    const uint8_t *script;  /* or slot 1 frame by frame (then level) */
    int script_len, frame_no;
} drv;

bool dmx_driver_install(dmx_port_t n, const dmx_config_t *c, const dmx_personality_t *p, int count)
{
    (void)c; (void)p; (void)count;
    if (drv.install_fail || drv.installed[n]) return false;
    drv.installed[n] = true;
    drv.install_core = s_core;
    drv.installs++;
    return true;
}
bool dmx_driver_delete(dmx_port_t n)
{
    if (!drv.installed[n]) return false;
    if (drv.delete_refuse) {
        drv.delete_refuse--;
        return false;
    }
    drv.installed[n] = false;
    return true;
}
bool dmx_driver_is_installed(dmx_port_t n) { return drv.installed[n]; }
static uint16_t s_start_address[4] = {1, 1, 1, 1};
uint16_t dmx_get_start_address(dmx_port_t n) { return s_start_address[n]; }
bool dmx_set_start_address(dmx_port_t n, uint16_t a) { s_start_address[n] = a; return true; }
bool dmx_set_pin(dmx_port_t n, int tx, int rx, int en) { (void)n; (void)tx; (void)rx; (void)en; return true; }
rdm_pid_t dmx_parameter_commit(dmx_port_t n)
{
    if (!drv.installed[n]) drv.commit_after_delete++;
    if (!drv.staged) return 0;
    drv.staged--;
    drv.commits++;
    return 0xF0;
}
const rdm_uid_t *rdm_uid_get(dmx_port_t n)
{
    static const rdm_uid_t me = {0x05E0, 0x00000001};
    (void)n;
    return &me;
}
bool rdm_send_response(dmx_port_t n) { (void)n; drv.responses++; return true; }
size_t rdm_get_identify_device(dmx_port_t n, bool *i) { (void)n; *i = drv.identify; return 1; }

static uint32_t s_seq;      /* the driver's number of the last saved level frame */

size_t dmx_receive(dmx_port_t n, dmx_packet_t *pkt, TickType_t w)
{
    (void)n;
    if (drv.rx_left) {                  /* a packet every 23 ms */
        drv.rx_left--;
        T += 23000;
        if (!drv.rdm) {
            s_seq++;                    /* a level frame the interrupt saved */
            drv.frame_no++;
        }
        *pkt = (dmx_packet_t){.err = DMX_OK, .sc = drv.rdm ? 0xCC : 0, .size = DMX_FRAME_SIZE,
                              .is_rdm = drv.rdm};
        if (drv.rx_left == 0 && drv.silent_left == 0) P1->run = false;
        return DMX_FRAME_SIZE;
    }
    T += (int64_t)w * 1000;             /* nothing on the line */
    if (drv.silent_left == 0 || --drv.silent_left == 0) P1->run = false;
    *pkt = (dmx_packet_t){.err = DMX_ERR_TIMEOUT};
    return 0;
}
size_t dmx_read_received(dmx_port_t n, void *d, size_t len, uint32_t *seq)
{
    (void)n;
    memset(d, 0, len);
    int f = drv.frame_no - 1;
    ((uint8_t *)d)[1] = drv.script && f >= 0 && f < drv.script_len ? drv.script[f] : drv.level;
    *seq = s_seq;
    return s_seq ? len : 0;
}

/* ---- callbacks ----------------------------------------------------------- */

static struct { int frames, losses, idents; uint8_t first, max; bool ident; size_t size; } cb;

static void on_rx(uint8_t port, const uint8_t *data, size_t size, void *ud)
{
    (void)port; (void)ud;
    cb.frames++;
    cb.first = data[0];
    if (data[0] > cb.max) cb.max = data[0];
    cb.size = size;
}
static void on_loss(uint8_t port, void *ud) { (void)port; (void)ud; cb.losses++; }
static void on_ident(uint8_t port, bool on, void *ud) { (void)port; (void)ud; cb.idents++; cb.ident = on; }

/* ---- helpers ----------------------------------------------------------- */

static esp_err_t configure(dmx_mode_t mode)
{
    port_config_t c = {.mode = mode};
    xSemaphoreGive(P1->in_done);        /* the task we don't run */
    return dmx_handler_configure_port(1, &c);
}

static void reset(void)
{
    if (s_dmx.initialized) {
        for (int i = 0; i < DMX_PORT_MAX; i++) xSemaphoreGive(s_dmx.ports[i].in_done);
        drv.delete_refuse = 0;
        dmx_handler_deinit();
    }
    memset(&drv, 0, sizeof(drv));
    memset(&cb, 0, sizeof(cb));
    s_deadlocks = s_create_fail = 0;
    s_on_timeout = NULL;
    s_core = BOARD_CORE_NET;
    s_seq = 0;
    T = 1000000;
    dmx_handler_init();
    dmx_handler_register_rx_callback(1, on_rx, NULL);
    dmx_handler_register_loss_callback(1, on_loss, NULL);
    dmx_handler_register_identify_callback(1, on_ident, NULL);
    configure(DMX_MODE_RDM_RESPONDER);
    dmx_handler_start_port(1);
}

/* ---- stopping a port --------------------------------------------------- */

static int s_slow_task_waits, s_waits_with_driver;
static void slow_task(void)
{
    if (drv.installed[P1->dmx_num]) s_waits_with_driver++;
    if (++s_slow_task_waits == 3) xSemaphoreGive(P1->in_done);   /* stops at last */
}

static void test_stop_waits_for_a_slow_task(void)
{
    int64_t t0 = T;
    s_slow_task_waits = s_waits_with_driver = 0;
    s_on_timeout = slow_task;
    CHECK_EQ(dmx_handler_stop_port(1), ESP_OK);
    CHECK_EQ(s_slow_task_waits, 3);
    CHECK_EQ(s_waits_with_driver, 3);           /* the driver stayed until then */
    CHECK(!drv.installed[P1->dmx_num]);
    CHECK(T - t0 >= 3 * 1500000);
    CHECK_EQ(dmx_handler_start_port(1), ESP_OK);
}

/* ---- the input task ------------------------------------------------------ */

static void test_frames_reach_the_callback(void)
{
    configure(DMX_MODE_INPUT);
    CHECK_EQ(dmx_handler_start_port(1), ESP_OK);
    drv.level = 77;
    drv.rx_left = 50;
    drv.silent_left = 10;               /* 2 s of nothing: signal lost */
    input_task(P1);
    CHECK_EQ(cb.frames, 50);
    CHECK_EQ(cb.first, 77);
    CHECK_EQ(cb.size, DMX_CHANNEL_COUNT);
    CHECK_EQ(cb.losses, 1);
    dmx_port_status_t st;
    CHECK_EQ(dmx_handler_get_port_status(1, &st), ESP_OK);
    CHECK(!st.stats.signal_present);
    CHECK_EQ(st.stats.frames_received, 50);
    CHECK_EQ(st.stats.last_slot_count, 512);
    dmx_input_analysis_t an;
    CHECK_EQ(dmx_handler_get_analysis(1, &an), ESP_OK);
    CHECK_EQ(an.slots_max, 512);
    CHECK_EQ(an.frames, 50);
    CHECK_EQ(an.refresh_hz, 0);         /* the signal is gone */
}

/* Noise that changes one frame never reaches the relays; a real change does */
static void test_glitch_kept_out(void)
{
    static const uint8_t s[] = {0, 0, 0, 0, 0, 255, 0, 0, 0, 0, 0};
    configure(DMX_MODE_INPUT);
    CHECK_EQ(dmx_handler_start_port(1), ESP_OK);
    drv.script = s;
    drv.script_len = drv.rx_left = (int)sizeof(s);
    input_task(P1);
    CHECK_EQ(cb.frames, (int)sizeof(s));
    CHECK_EQ(cb.max, 0);
    dmx_port_status_t st;
    CHECK_EQ(dmx_handler_get_port_status(1, &st), ESP_OK);
    CHECK_EQ(st.stats.glitches, 1);
}

static void test_real_change_passes(void)
{
    static const uint8_t s[] = {0, 0, 0, 255, 255, 255, 255};
    configure(DMX_MODE_INPUT);
    CHECK_EQ(dmx_handler_start_port(1), ESP_OK);
    drv.script = s;
    drv.script_len = drv.rx_left = (int)sizeof(s);
    input_task(P1);
    CHECK_EQ(cb.first, 255);
    dmx_port_status_t st;
    CHECK_EQ(dmx_handler_get_port_status(1, &st), ESP_OK);
    CHECK_EQ(st.stats.glitches, 0);
}

static void test_responder_answers_and_identify(void)
{
    drv.rdm = true;
    drv.identify = true;
    drv.rx_left = 3;
    input_task(P1);
    CHECK_EQ(drv.responses, 3);
    CHECK_EQ(cb.idents, 1);             /* only on a change */
    CHECK(cb.ident);
    CHECK_EQ(cb.frames, 0);             /* RDM is not level data */

    configure(DMX_MODE_INPUT);          /* a plain input never answers */
    dmx_handler_start_port(1);
    drv.responses = 0;
    drv.rx_left = 3;
    input_task(P1);
    CHECK_EQ(drv.responses, 0);
}

static void test_responder_start_address(void)
{
    dmx_responder_info_t r = {.footprint = 8, .description = "8 relays",
                              .product_category = 0x0700, .start_address = 20};
    dmx_handler_set_responder_info(&r);
    configure(DMX_MODE_RDM_RESPONDER);
    CHECK_EQ(dmx_handler_start_port(1), ESP_OK);
    CHECK_EQ(dmx_handler_get_start_address(1), 20);
    CHECK_EQ(dmx_handler_set_start_address(1, 30), ESP_OK);
    CHECK_EQ(dmx_handler_get_start_address(1), 30);
    CHECK_EQ(dmx_handler_set_start_address(1, 0), ESP_ERR_INVALID_ARG);
    configure(DMX_MODE_INPUT);          /* not a responder: no address */
    dmx_handler_start_port(1);
    CHECK_EQ(dmx_handler_get_start_address(1), 0);
    dmx_handler_set_responder_info(NULL);
}

/* ---- driver installs and saving ---------------------------------------- */

static void test_install_on_dmx_core(void)
{
    CHECK_EQ(drv.installs, 1);
    CHECK_EQ(drv.install_core, BOARD_CORE_DMX);
    CHECK_EQ(s_deadlocks, 0);
}

static void test_install_without_the_task(void)
{
    configure(DMX_MODE_INPUT);
    s_create_fail = 1;
    CHECK_EQ(dmx_handler_start_port(1), ESP_OK);
    CHECK_EQ(drv.installs, 2);
}

static void test_install_fails(void)
{
    configure(DMX_MODE_INPUT);
    drv.install_fail = 1;
    CHECK(dmx_handler_start_port(1) != ESP_OK);
    dmx_port_status_t st;
    dmx_handler_get_port_status(1, &st);
    CHECK(!st.is_active);
}

static void test_uninstall_busy_driver(void)
{
    drv.delete_refuse = 3;          /* busy for a moment */
    configure(DMX_MODE_INPUT);
    CHECK_EQ(dmx_handler_start_port(1), ESP_OK);
    CHECK_EQ(drv.installs, 2);

    drv.delete_refuse = 1000;       /* stuck */
    configure(DMX_MODE_INPUT);
    CHECK(P1->driver_installed);
    CHECK(dmx_handler_start_port(1) != ESP_OK);
    drv.delete_refuse = 0;          /* free again */
    CHECK_EQ(dmx_handler_start_port(1), ESP_OK);
    CHECK_EQ(drv.installs, 3);
}

static void test_saved_while_dmx_runs(void)
{
    drv.staged = 2;
    drv.rx_left = 100;              /* 2.3 s */
    input_task(P1);
    CHECK_EQ(drv.commits, 2);
    CHECK_EQ(drv.commit_after_delete, 0);
}

static void test_plain_input_saves_nothing(void)
{
    configure(DMX_MODE_INPUT);
    CHECK_EQ(dmx_handler_start_port(1), ESP_OK);
    drv.staged = 1;
    drv.rx_left = 100;
    input_task(P1);
    CHECK_EQ(drv.commits, 0);
}

/* Ghost Relay never sends DMX: the driver refuses the sending modes
 * (config_sanitize() and the board's mode list refuse them too) */
static void test_refuses_sending_modes(void)
{
    CHECK_EQ(configure(DMX_MODE_OUTPUT), ESP_ERR_NOT_SUPPORTED);
    CHECK_EQ(configure(DMX_MODE_RDM_MASTER), ESP_ERR_NOT_SUPPORTED);
    CHECK(P1->is_active);           /* the running responder was left alone */
    CHECK_EQ(configure(DMX_MODE_INPUT), ESP_OK);
    CHECK_EQ(configure(DMX_MODE_DISABLED), ESP_OK);
    CHECK_EQ(dmx_handler_start_port(1), ESP_OK);
    CHECK(!P1->is_active);          /* off stays off */
}

int main(void)
{
    RUN(test_install_on_dmx_core);
    RUN(test_stop_waits_for_a_slow_task);
    RUN(test_frames_reach_the_callback);
    RUN(test_glitch_kept_out);
    RUN(test_real_change_passes);
    RUN(test_responder_answers_and_identify);
    RUN(test_responder_start_address);
    RUN(test_install_without_the_task);
    RUN(test_install_fails);
    RUN(test_uninstall_busy_driver);
    RUN(test_saved_while_dmx_runs);
    RUN(test_plain_input_saves_nothing);
    RUN(test_refuses_sending_modes);
    return test_summary();
}
