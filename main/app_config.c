/*
 * Applies the settings (config_get()) to the running system: the DMX ports,
 * the output universe (merge engine and the routing read by the receive
 * callbacks), the outputs, and the sACN multicast groups. Runs on the main
 * task (EV_APPLY) under g_app.apply_lock.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "esp_task_wdt.h"
#include "merge_engine.h"
#include "output_driver.h"
#include "led_manager.h"
#include "app.h"

static const char *TAG = "main";

static const char *dmx_mode_to_string(dmx_mode_t mode)
{
    switch (mode) {
        case DMX_MODE_DISABLED:      return "Disabled";
        case DMX_MODE_INPUT:         return "DMX Input";
        case DMX_MODE_RDM_RESPONDER: return "RDM Responder";
        default:                     return "Unknown";
    }
}

void app_config_changed(void *user_data)
{
    xEventGroupSetBits(g_app.events, EV_APPLY);
}

static uint8_t wired_priority(uint8_t prec)
{
    switch (prec) {
        case OUT_PREC_WIRED:   return MERGE_WIRED_FIRST_PRIORITY;
        case OUT_PREC_NETWORK: return MERGE_NETWORK_FIRST_PRIORITY;
        default:               return MERGE_ARTNET_PRIORITY;
    }
}

/* The output universe: its merge slot and live routing */
static void apply_out_universe(const config_t *c)
{
    const out_universe_config_t *u = &c->outputs.universe;
    out_route_t *o = &g_app.out;
    bool on = outputs_count() > 0 && !g_app.safe_mode;
    uint8_t wired = (on && u->from != OUT_FROM_NETWORK) ? u->wired_port : 0;
    if (o->wired_port && o->wired_port != wired) app_drop_wired(o->wired_port);
    o->enabled = false;   /* callbacks stop routing while it changes */
    if (on) {
        merge_engine_config(MERGE_SLOT_OUT, u->merge_mode, (uint32_t)c->merge.timeout_seconds * 1000);
        merge_engine_set_protocol_mode(MERGE_SLOT_OUT, u->protocol_mode);
        /* the output engine applies each channel's own loss action */
        merge_engine_set_loss_behavior(MERGE_SLOT_OUT, LOSS_HOLD_LAST_LOOK, NULL);
    }
    o->from = u->from;
    o->wired_port = wired;
    o->wired_priority = wired_priority(u->precedence);
    o->proto = u->protocol_mode;
    o->artnet = u->artnet;
    o->sacn = u->sacn;
    o->enabled = on;
    if (on) {
        ESP_LOGI(TAG, "Output universe: Art-Net %u (%u:%u:%u), sACN %u, %s, wired DMX from port %u",
                 u->artnet, (u->artnet >> 8) & 0x7F, (u->artnet >> 4) & 0xF, u->artnet & 0xF,
                 u->sacn, config_out_from_name(u->from), wired);
    }
}

/*
 * RDM responder ports of a relay unit say what the unit is: one personality
 * with the patch's footprint, "N relays", product category power control,
 * and the patch's start address. docs/DESIGN.md, Stage 1, "RDM".
 */
static dmx_responder_info_t s_resp;
static bool s_resp_valid;

/* Set the responder info from the settings; true if ports must restart
 * (footprint, name or category changed: only read at port start) */
static bool responder_update(const config_t *c)
{
    if (outputs_count() == 0) {
        bool was = s_resp_valid;
        s_resp_valid = false;
        dmx_handler_set_responder_info(NULL);
        return was;
    }
    dmx_responder_info_t r = {0};
    uint16_t fp = app_outputs_footprint_of(c);
    r.footprint = fp ? fp : 1;
    snprintf(r.description, sizeof(r.description), "%u %s", outputs_count(),
             outputs_count() == 1 ? "output" : "outputs");
    for (int i = 0; i < outputs_count(); i++) {
        if (c->outputs.engine.ch[i].kind != OUTPUT_KIND_SWITCH) break;
        if (i == outputs_count() - 1) {
            snprintf(r.description, sizeof(r.description), "%u %s", outputs_count(),
                     outputs_count() == 1 ? "relay" : "relays");
        }
    }
    r.product_category = RDM_PRODUCT_CATEGORY_POWER;
    /* Custom patch: the address of channel 1 (an RDM change is refused) */
    r.start_address = c->outputs.patch.mode == OUTPUT_PATCH_CUSTOM
                    ? c->outputs.patch.custom[0] : c->outputs.patch.start;
    if (r.start_address < 1 || r.start_address + r.footprint > 513) r.start_address = 1;
    bool restart = !s_resp_valid || r.footprint != s_resp.footprint ||
                   r.product_category != s_resp.product_category ||
                   strcmp(r.description, s_resp.description) != 0;
    s_resp = r;
    s_resp_valid = true;
    dmx_handler_set_responder_info(&r);
    return restart;
}

void app_rdm_address_sync(void)
{
    if (!s_resp_valid) return;
    for (int p = 1; p <= NPORTS; p++) {
        uint16_t a = dmx_handler_get_start_address((uint8_t)p);
        if (a == 0 || a == s_resp.start_address) continue;
        config_lock();
        config_t *c = config_get();
        bool ok = c->outputs.patch.mode == OUTPUT_PATCH_CONSECUTIVE && a + s_resp.footprint <= 513;
        if (ok) {
            c->outputs.patch.start = a;
            config_sanitize(c);
            s_resp.start_address = c->outputs.patch.start;
        }
        config_unlock();
        if (ok) {
            ESP_LOGI(TAG, "Port %d: RDM set the start address to %u", p, a);
            xEventGroupSetBits(g_app.events, EV_SAVE | EV_APPLY);
        } else {
            ESP_LOGW(TAG, "Port %d: RDM start address %u refused (custom patch or too high)", p, a);
        }
        /* the other responder ports (and a refused change) follow the settings */
        for (int q = 1; q <= NPORTS; q++) {
            if (dmx_handler_get_start_address((uint8_t)q) != 0) {
                dmx_handler_set_start_address((uint8_t)q, s_resp.start_address);
            }
        }
        return;
    }
}

void app_apply_config(void)
{
    xSemaphoreTake(g_app.apply_lock, portMAX_DELAY);
    /* Copy an RDM address change into the settings before the snapshot, so
     * applying them doesn't undo it */
    app_rdm_address_sync();
    /* A copy: restarting a port can take seconds, and the web UI or Art-Net
     * may change the settings meanwhile (they ask for another apply) */
    config_t *snap = config_snapshot();
    config_t *c = snap ? snap : config_get();   /* out of memory: the live ones */
    bool resp_restart = responder_update(c);
    led_manager_set_brightness(c->node_info.led_brightness);

    /* The output universe first: a port that stops drops its wired source */
    apply_out_universe(c);

    for (int p = 1; p <= NPORTS; p++) {
        port_config_t pc = *config_port(c, p);
        if (g_app.safe_mode) {
            pc.mode = DMX_MODE_DISABLED;   /* boot-loop guard: DMX hardware off (app_boot_guard.c) */
        }
        bool hw_changed = !g_app.applied_valid || pc.mode != g_app.port_mode[p - 1] ||
                          (resp_restart && pc.mode == DMX_MODE_RDM_RESPONDER);
        if (hw_changed) {
            /* Restarting a port can take a few seconds: tell the task
             * watchdog the main task is still going (before the main loop
             * starts it is not watched yet) */
            if (esp_task_wdt_status(NULL) == ESP_OK) {
                esp_task_wdt_reset();
            }
            g_app.port_mode[p - 1] = DMX_MODE_DISABLED;   /* callbacks ignore it meanwhile */
            app_drop_wired((uint8_t)p);
            ESP_LOGI(TAG, "Port %d: %s", p, dmx_mode_to_string(pc.mode));
            esp_err_t err = dmx_handler_configure_port(p, &pc);
            if (err == ESP_OK && pc.mode != DMX_MODE_DISABLED) {
                err = dmx_handler_start_port(p);
            }
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "Port %d failed to start: %s", p, esp_err_to_name(err));
                artnet_receiver_set_node_report(ARTNET_RC_DMX_ERROR, "DMX port failed to start");
            }
        } else if (s_resp_valid) {
            uint16_t now_at = dmx_handler_get_start_address((uint8_t)p);
            if (now_at && now_at != s_resp.start_address) {
                dmx_handler_set_start_address((uint8_t)p, s_resp.start_address);
            }
        }
        g_app.port_mode[p - 1] = pc.mode;
    }
    g_app.applied_valid = true;

    app_outputs_apply(c);

    /* sACN: join exactly the universe the outputs listen to */
#if CONFIG_NODE_SACN
    app_update_sacn_groups();
#endif

    free(snap);
    xSemaphoreGive(g_app.apply_lock);
    artnet_receiver_notify_change(false);
}
