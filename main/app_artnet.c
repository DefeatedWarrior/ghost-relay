/*
 * Art-Net node behaviour: what ArtPollReply reports (artnet_status), remote
 * programming with ArtAddress and ArtIpProg. Changes are written to the
 * settings here and saved / applied by the main task (EV_SAVE, EV_APPLY,
 * EV_NETCFG).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_app_desc.h"
#include "esp_log.h"
#include "lwip/inet.h"
#include "merge_engine.h"
#include "app.h"

static const char *TAG = "main";

/* Art-Net VersInfo: major.minor of PROJECT_VER ("1.2.0" -> 0x0102) */
static uint16_t artnet_version(void)
{
    char *end;
    unsigned long major = strtoul(esp_app_get_description()->version, &end, 10);
    unsigned long minor = *end == '.' ? strtoul(end + 1, NULL, 10) : 0;
    return (uint16_t)(((major & 0xFF) << 8) | (minor & 0xFF));
}

// ============================================================================
// Art-Net node status / ArtAddress
// ============================================================================

/* What a controller is told the output universe does on loss: the action of
 * the first patched channel (switches: off = zero, on = full) */
static uint8_t out_failsafe(const config_t *c)
{
    uint16_t r[OUTPUT_MAX];
    output_patch_resolve(&c->outputs.patch, &c->outputs.engine, r);
    for (int i = 0; i < c->outputs.engine.count; i++) {
        if (!r[i]) continue;
        switch (c->outputs.engine.ch[i].loss) {
            case OUTPUT_LOSS_OFF: return ARTNET_FAILSAFE_ZERO;
            case OUTPUT_LOSS_ON:  return ARTNET_FAILSAFE_FULL;
            default:              return ARTNET_FAILSAFE_HOLD;
        }
    }
    return ARTNET_FAILSAFE_ZERO;
}

/* The output universe is the node's one Art-Net output port (bind index 1) */
void app_artnet_status(artnet_node_status_t *st, void *user_data)
{
    config_t *c = config_get();

    snprintf(st->short_name, sizeof(st->short_name), "%s", c->node_info.short_name);
    snprintf(st->long_name, sizeof(st->long_name), "%s", c->node_info.long_name);

    network_ip_info_t ni;
    memset(&ni, 0, sizeof(ni));
    network_get_ip_info(&ni);
    memcpy(st->ip, &ni.ip, 4);          /* network order = wire order */
    memcpy(st->netmask, &ni.netmask, 4);
    memcpy(st->mac, ni.mac, 6);
    st->dhcp = ni.dhcp;
    st->firmware_version = artnet_version();
    st->failsafe = out_failsafe(c);
    st->indicator = g_app.indicator;

    const out_universe_config_t *u = &c->outputs.universe;
    artnet_port_status_t *ap = &st->ports[0];
    memset(ap, 0, sizeof(*ap));
    ap->enabled = g_app.out.enabled && u->from != OUT_FROM_WIRED;
    if (!ap->enabled) return;
    ap->is_input = false;
    ap->port_address = u->artnet & 0x7FFF;
    ap->ltp = u->merge_mode == MERGE_MODE_LTP;
    ap->sacn = u->protocol_mode == PROTOCOL_SACN_ONLY;
    ap->failsafe = st->failsafe;
    ap->data_active = merge_engine_is_output_active(MERGE_SLOT_OUT);
    merge_source_info_t src[MERGE_MAX_SOURCES];
    uint8_t n = merge_engine_get_sources(MERGE_SLOT_OUT, src, MERGE_MAX_SOURCES);
    int contributing = 0;
    for (uint8_t i = 0; i < n; i++) contributing += src[i].contributing;
    ap->merging = contributing > 1;
}

/* ArtAddress: names, SwOut (Net / Sub-Net / Universe) of the output
 * universe, merge mode, cancel merge, protocol, AcFail as every patched
 * channel's loss action (Hold = stay, Zero = off, Full = on), the LED */
void app_artnet_address(const artnet_address_cmd_t *cmd, void *user_data)
{
    if (cmd->port != 1) {
        return;     /* a port this node doesn't have: never program another one */
    }
    struct in_addr from = {.s_addr = cmd->source_ip};
    ESP_LOGI(TAG, "ArtAddress from %s (command 0x%02x)", inet_ntoa(from), cmd->command);

    uint8_t op = cmd->command, hi = op & 0xF0, idx = op & 0x0F;
    bool changed = false, short_named = false, long_named = false;

    /* The settings part, under the settings lock (the web UI may be saving
     * at the same moment); what it sets off happens after */
    config_lock();
    config_t *c = config_get();
    out_universe_config_t *u = &c->outputs.universe;
    if (cmd->short_name && strcmp(cmd->short_name, c->node_info.short_name) != 0) {
        snprintf(c->node_info.short_name, sizeof(c->node_info.short_name), "%s", cmd->short_name);
        short_named = changed = true;
    }
    if (cmd->long_name && strcmp(cmd->long_name, c->node_info.long_name) != 0) {
        snprintf(c->node_info.long_name, sizeof(c->node_info.long_name), "%s", cmd->long_name);
        long_named = changed = true;
    }
    uint16_t old_addr = u->artnet;
    uint16_t addr = artnet_address_apply(cmd, u->artnet, false, 0);
    if (addr != u->artnet) {
        u->artnet = addr;
        changed = true;
    }
    int loss = op == ARTNET_AC_FAIL_HOLD ? OUTPUT_LOSS_STAY :
               op == ARTNET_AC_FAIL_ZERO ? OUTPUT_LOSS_OFF :
               op == ARTNET_AC_FAIL_FULL ? OUTPUT_LOSS_ON : -1;
    if (loss >= 0) {
        uint16_t r[OUTPUT_MAX];
        output_patch_resolve(&c->outputs.patch, &c->outputs.engine, r);
        for (int i = 0; i < c->outputs.engine.count; i++) {
            if (r[i] && c->outputs.engine.ch[i].loss != loss) {
                c->outputs.engine.ch[i].loss = (uint8_t)loss;
                changed = true;
            }
        }
    }
    if (idx == 0) {
        if (hi == ARTNET_AC_MERGE_LTP0 && u->merge_mode != MERGE_MODE_LTP) {
            u->merge_mode = MERGE_MODE_LTP; changed = true;
        } else if (hi == ARTNET_AC_MERGE_HTP0 && u->merge_mode != MERGE_MODE_HTP) {
            u->merge_mode = MERGE_MODE_HTP; changed = true;
        } else if (hi == ARTNET_AC_ARTNET_SEL0 && u->protocol_mode != PROTOCOL_ARTNET_ONLY) {
            u->protocol_mode = PROTOCOL_ARTNET_ONLY; changed = true;
        } else if (hi == ARTNET_AC_ACN_SEL0 && u->protocol_mode != PROTOCOL_SACN_ONLY) {
            u->protocol_mode = PROTOCOL_SACN_ONLY; changed = true;
        }
    }
    if (changed) config_sanitize(c);
    config_unlock();

    if (short_named) artnet_receiver_set_node_report(ARTNET_RC_SH_NAME_OK, "Short name programmed");
    if (long_named) artnet_receiver_set_node_report(ARTNET_RC_LO_NAME_OK, "Long name programmed");
    if (addr != old_addr) ESP_LOGI(TAG, "Output universe Port-Address %u -> %u", old_addr, addr);

    switch (op) {
        case ARTNET_AC_LED_NORMAL: g_app.indicator = 0; app_update_indicator(); break;
        case ARTNET_AC_LED_MUTE:   g_app.indicator = 2; app_update_indicator(); break;
        case ARTNET_AC_LED_LOCATE: g_app.indicator = 1; app_update_indicator(); break;
        case ARTNET_AC_CANCEL_MERGE: merge_engine_cancel_merge(MERGE_SLOT_OUT); break;
        case ARTNET_AC_FAIL_RECORD:
            artnet_receiver_set_node_report(ARTNET_RC_CONFIG_ERR, "No failsafe record: set each output's loss action");
            break;
        default:
            if (idx == 0 && (hi == ARTNET_AC_MERGE_LTP0 || hi == ARTNET_AC_MERGE_HTP0)) {
                merge_engine_resume_merge(MERGE_SLOT_OUT);
            }
            if (idx == 0 && hi == ARTNET_AC_CLEAR_OP0) {
                merge_engine_blackout(MERGE_SLOT_OUT);
                app_outputs_kick();
            }
            break;
    }
    if (changed) xEventGroupSetBits(g_app.events, EV_SAVE | EV_APPLY);
}

// ============================================================================
// ArtIpProg (remote IP programming)
// ============================================================================

static void ip_to_bytes(const char *s, uint8_t out[4])
{
    struct in_addr a = {0};
    memset(out, 0, 4);
    if (s && s[0] && inet_aton(s, &a)) memcpy(out, &a.s_addr, 4);
}

static void bytes_to_ip(const uint8_t b[4], char *out, size_t size)
{
    snprintf(out, size, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
}

static bool ip_nonzero(const uint8_t b[4])
{
    return b[0] | b[1] | b[2] | b[3];
}

static void program_ip(const artnet_ipprog_cmd_t *cmd, artnet_ipprog_reply_t *reply,
                       const network_ip_info_t *nip, const network_sta_info_t *sta_in,
                       struct in_addr from);

void app_on_artnet_ipprog(const artnet_ipprog_cmd_t *cmd, artnet_ipprog_reply_t *reply,
                          void *user_data)
{
    network_ip_info_t ni;
    memset(&ni, 0, sizeof(ni));
    network_get_ip_info(&ni);
    memcpy(reply->ip, &ni.ip, 4);
    memcpy(reply->mask, &ni.netmask, 4);
    memcpy(reply->gateway, &ni.gateway, 4);
    reply->dhcp = ni.dhcp;

    if (!cmd->program) return;   /* query */
    struct in_addr from = {.s_addr = cmd->source_ip};
    network_sta_info_t sta;
    memset(&sta, 0, sizeof(sta));
    if (ni.state == NETWORK_WIFI_STA_CONNECTED) {
        network_get_sta_info(&sta);
    }

    /* Under the settings lock from here (the web UI may be saving) */
    config_lock();
    program_ip(cmd, reply, &ni, &sta, from);
    config_unlock();
}

static void program_ip(const artnet_ipprog_cmd_t *cmd, artnet_ipprog_reply_t *reply,
                       const network_ip_info_t *nip, const network_sta_info_t *sta_in,
                       struct in_addr from)
{
    config_t *c = config_get();
    network_ip_info_t ni = *nip;
    if (!c->node_info.allow_ip_prog) {
        ESP_LOGW(TAG, "ArtIpProg from %s ignored (disabled in the settings)", inet_ntoa(from));
        return;
    }

    /* Which settings: the interface the console reached us on */
    bool *use_static;
    char *ip, *gw, *mask;
    const char *what;
    if (ni.state == NETWORK_ETHERNET_CONNECTED) {
        use_static = &c->network.eth_use_static_ip;
        ip = c->network.eth_static_ip;
        gw = c->network.eth_gateway;
        mask = c->network.eth_netmask;
        what = "Ethernet";
    } else if (ni.state == NETWORK_WIFI_STA_CONNECTED) {
        config_wifi_profile_t *wp = NULL;
        for (int i = 0; i < c->network.wifi_profile_count; i++) {
            if (strcmp(c->network.wifi_profiles[i].ssid, sta_in->ssid) == 0) {
                wp = &c->network.wifi_profiles[i];
                break;
            }
        }
        if (!wp) return;
        use_static = &wp->use_static_ip;
        ip = wp->static_ip;
        gw = wp->gateway;
        mask = wp->netmask;
        what = "WiFi";
    } else {
        ESP_LOGW(TAG, "ArtIpProg ignored: the access point address is fixed");
        return;
    }

    bool was_static = *use_static;
    char old_ip[16], old_gw[16], old_mask[16];
    snprintf(old_ip, sizeof(old_ip), "%s", ip);
    snprintf(old_gw, sizeof(old_gw), "%s", gw);
    snprintf(old_mask, sizeof(old_mask), "%s", mask);

    if (cmd->dhcp || cmd->reset_default) {
        *use_static = false;
    } else if (cmd->set_ip || cmd->set_mask || cmd->set_gateway) {
        /* Start from what is in use now, so a partial command keeps the rest */
        uint8_t nip[4], nmask[4], ngw[4];
        memcpy(nip, reply->ip, 4);
        memcpy(nmask, reply->mask, 4);
        memcpy(ngw, reply->gateway, 4);
        if (*use_static) {
            ip_to_bytes(ip, nip);
            ip_to_bytes(mask, nmask);
            ip_to_bytes(gw, ngw);
        }
        if (cmd->set_ip) memcpy(nip, cmd->ip, 4);
        if (cmd->set_mask) memcpy(nmask, cmd->mask, 4);
        if (cmd->set_gateway) memcpy(ngw, cmd->gateway, 4);
        if (!ip_nonzero(nip) || !ip_nonzero(nmask)) {
            ESP_LOGW(TAG, "ArtIpProg ignored: no address / mask");
            return;
        }
        *use_static = true;
        bytes_to_ip(nip, ip, 16);
        bytes_to_ip(nmask, mask, 16);
        if (ip_nonzero(ngw)) {
            bytes_to_ip(ngw, gw, 16);
        } else {
            gw[0] = '\0';
        }
    }

    bool changed = was_static != *use_static ||
                   (*use_static && (strcmp(old_ip, ip) || strcmp(old_gw, gw) || strcmp(old_mask, mask)));
    if (!changed) return;

    if (*use_static) {
        ip_to_bytes(ip, reply->ip);
        ip_to_bytes(mask, reply->mask);
        ip_to_bytes(gw, reply->gateway);
        reply->dhcp = false;
        ESP_LOGW(TAG, "ArtIpProg from %s: %s static %s / %s gw %s", inet_ntoa(from), what,
                 ip, mask, gw[0] ? gw : "-");
    } else {
        reply->dhcp = true;
        ESP_LOGW(TAG, "ArtIpProg from %s: %s back to DHCP", inet_ntoa(from), what);
    }
    config_sanitize(c);
    xEventGroupSetBits(g_app.events, EV_SAVE | EV_NETCFG);
}
