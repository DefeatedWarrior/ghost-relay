/*
 * Into the output universe (merge slot MERGE_SLOT_OUT):
 *
 *   Art-Net rx / sACN rx  -> merge engine -> output task (app_outputs.c)
 *   wired DMX input       -> merge engine, at the priority of the universe's
 *                            precedence (wired first / network first / highest)
 *   ArtSync / E1.31 sync  -> latch the merged levels, kick the output task
 *
 * Nothing goes the other way: the DMX ports send nothing to the network.
 * Everything here runs on the network / DMX tasks: it reads g_app and hands
 * anything slow to the main task through g_app.events.
 */
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "lwip/inet.h"
#include "led_manager.h"
#include "merge_engine.h"
#include "output_driver.h"
#include "app.h"

/* White flash per packet (boards without outputs); relay units show a
 * steady pattern instead (app_indicator.c) */
static inline void data_pulse(void)
{
    if (outputs_count() == 0) led_manager_pulse();
}

static const char *TAG = "main";

#define APP_NOT_ROUTED_NOTE_US (5 * 1000 * 1000) /* "not routed" log at most every 5 s */

void app_on_network_up(void)
{
    network_ip_info_t ni;
    if (network_get_ip_info(&ni) != ESP_OK || ni.ip == 0) {
        return;
    }
    struct in_addr ip = {.s_addr = ni.ip};
    ESP_LOGI(TAG, "Network up on %s (%s)", inet_ntoa(ip),
             ni.state == NETWORK_ETHERNET_CONNECTED ? "Ethernet" :
             ni.state == NETWORK_WIFI_STA_CONNECTED ? "WiFi" : "AP");

    /* lwIP only joins multicast groups on interfaces that exist at join
     * time, so every new interface needs the sACN groups joined again */
#if CONFIG_NODE_SACN
    sacn_receiver_refresh_subscriptions();
#endif
    /* Let controllers see the node (and its new IP) straight away */
    artnet_receiver_notify_change(true);
}

// ============================================================================
// Network -> output universe
// ============================================================================

void app_on_artnet_dmx(uint16_t universe, const uint8_t *data,
                       uint16_t length, uint8_t sequence, uint32_t source_ip,
                       uint32_t sender, void *user_data)
{
    const out_route_t *o = &g_app.out;
    if (o->enabled && o->from != OUT_FROM_WIRED && o->proto != PROTOCOL_SACN_ONLY &&
        universe == o->artnet) {
        merge_input_t in = {
            .protocol = SOURCE_PROTOCOL_ARTNET,
            .source_ip = source_ip,
            .sender = sender,          /* two programs on one computer are two sources */
            .priority = MERGE_ARTNET_PRIORITY,
            .sequence = sequence,
            .check_sequence = sequence != 0,   /* 0 = sender doesn't sequence */
            .start_code = 0x00,
            .data = data,
            .length = length,
        };
        merge_engine_push(MERGE_SLOT_OUT, &in);
        app_outputs_kick();
        data_pulse();
        return;
    }

    /* A universe nobody listens to: the most common cause of "the relays
     * don't follow", so say so, but at most every few seconds (a console
     * line takes milliseconds and blocks this task) */
    static int64_t next_note_us;
    static uint32_t missed;
    missed++;
    int64_t now = esp_timer_get_time();
    if (now >= next_note_us) {
        next_note_us = now + APP_NOT_ROUTED_NOTE_US;
        ESP_LOGW(TAG, "Art-Net %u:%u:%u (port-address %u) not routed (%" PRIu32
                 " such packets since the last note); the outputs follow %u",
                 (universe >> 8) & 0x7F, (universe >> 4) & 0xF, universe & 0xF, universe,
                 missed, o->artnet);
        missed = 0;
    }
}

void app_on_sacn_dmx(const sacn_packet_info_t *pkt, void *user_data)
{
    if (pkt->preview && !pkt->terminated) {
        return;   /* preview data is for visualisers, not live output */
    }
    const out_route_t *o = &g_app.out;
    if (!o->enabled || o->from == OUT_FROM_WIRED || o->proto == PROTOCOL_ARTNET_ONLY ||
        pkt->universe != o->sacn) {
        return;
    }
    merge_input_t in = {
        .protocol = SOURCE_PROTOCOL_SACN,
        .source_ip = pkt->source_ip,
        .cid = pkt->cid,
        .name = pkt->source_name,
        .priority = pkt->priority,
        .sequence = pkt->sequence,
        .check_sequence = true,
        .start_code = pkt->start_code,
        .data = pkt->data,
        .length = pkt->length,
        .terminated = pkt->terminated,
        .sync_address = pkt->sync_address,
        .force_sync = (pkt->options & SACN_OPT_FORCE_SYNC) != 0,
    };
    merge_engine_push(MERGE_SLOT_OUT, &in);
    app_outputs_kick();
    if (pkt->start_code == 0x00) data_pulse();
}

// ============================================================================
// Synchronous output
// ============================================================================

void app_on_artnet_sync(uint32_t source_ip, void *user_data)
{
    if (merge_engine_artnet_sync(source_ip)) app_outputs_kick();
}

void app_on_sacn_sync(uint16_t sync_universe, const uint8_t *cid, uint32_t source_ip,
                      void *user_data)
{
    if (merge_engine_sacn_sync(sync_universe)) app_outputs_kick();
}

/* Other nodes' ArtPollReply: address clash warnings */
void app_on_artnet_poll_reply(const artnet_poll_reply_t *reply, bool ip_conflict, void *user_data)
{
    static int64_t last_warn_us;
    int64_t now = esp_timer_get_time();
    if (ip_conflict && (last_warn_us == 0 || now - last_warn_us > 60 * 1000000LL)) {
        last_warn_us = now;
        const uint8_t *m = reply->mac;
        ESP_LOGW(TAG, "IP address clash: \"%s\" (MAC %02X:%02X:%02X:%02X:%02X:%02X) uses this node's address",
                 reply->short_name, m[0], m[1], m[2], m[3], m[4], m[5]);
    }
}

/*
 * sACN multicast groups: the output universe plus every synchronization
 * universe its sources announce (joined while a source uses it, left once it
 * times out). Called from the main task only.
 */
void app_update_sacn_groups(void)
{
    uint16_t unis[SACN_MAX_UNIVERSES];
    uint8_t n = 0;
    const out_route_t *o = &g_app.out;
    if (o->enabled && o->from != OUT_FROM_WIRED && o->proto != PROTOCOL_ARTNET_ONLY) {
        unis[n++] = o->sacn;
        uint16_t cand[MERGE_MAX_SOURCES];
        uint8_t c = (uint8_t)merge_engine_sync_universes(MERGE_SLOT_OUT, cand, MERGE_MAX_SOURCES);
        for (uint8_t k = 0; k < c && n < SACN_MAX_UNIVERSES; k++) {
            bool dup = false;
            for (uint8_t j = 0; j < n; j++) dup |= unis[j] == cand[k];
            if (!dup) unis[n++] = cand[k];
        }
    }
    static uint16_t last[SACN_MAX_UNIVERSES];
    static uint8_t last_n = 0xFF;
    if (n == last_n && memcmp(unis, last, n * sizeof(uint16_t)) == 0) {
        return;
    }
    sacn_receiver_set_universes(unis, n);
    memcpy(last, unis, n * sizeof(uint16_t));
    last_n = n;
}

// ============================================================================
// Wired DMX -> output universe
// ============================================================================

void app_on_dmx_input(uint8_t port, const uint8_t *data, size_t size, void *user_data)
{
    (void)size;   /* always a full 512-slot buffer (dmx_handler fills in what a short frame leaves out) */
    if (port < 1 || port > NPORTS || !app_mode_is_input(g_app.port_mode[port - 1])) {
        return;
    }
    const out_route_t *o = &g_app.out;
    if (!o->enabled || o->from == OUT_FROM_NETWORK || o->wired_port != port) {
        return;
    }
    /* the port number stands in for the sender's address in the merge engine */
    static const char *const names[] = {"DMX in 1", "DMX in 2", "DMX in 3", "DMX in 4"};
    merge_input_t in = {
        .protocol = SOURCE_PROTOCOL_DMX_IN,
        .source_ip = port,
        .name = names[(port - 1) & 3],
        .priority = o->wired_priority,
        .start_code = 0x00,
        .data = data,
        .length = 512,
    };
    merge_engine_push(MERGE_SLOT_OUT, &in);
    app_outputs_kick();
}

void app_drop_wired(uint8_t port)
{
    static const uint8_t none[1];
    merge_input_t in = {
        .protocol = SOURCE_PROTOCOL_DMX_IN,
        .source_ip = port,
        .data = none,
        .terminated = true,
    };
    merge_engine_push(MERGE_SLOT_OUT, &in);
    app_outputs_kick();
}

/* Wired DMX stopped: out of the merge now, not after the source timeout
 * (brief: "remove that source straight away") */
void app_on_dmx_loss(uint8_t port, void *user_data)
{
    if (g_app.out.wired_port == port) app_drop_wired(port);
    ESP_LOGW(TAG, "Port %u: DMX input lost", port);
    artnet_receiver_notify_change(false);
}
