/*
 * Captive portal (web_server): the 404 handler redirects a device on the
 * node's own Wi-Fi to the setup page.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "config_manager.h"
#include "network_manager.h"
#include "web_internal.h"

static void ip_str(uint32_t ip, char out[16])
{
    const uint8_t *b = (const uint8_t *)&ip;   /* network byte order */
    snprintf(out, 16, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
}

/*
 * Unknown page. A device on the node's own Wi-Fi checking for internet
 * (captive.apple.com/hotspot-detect.html, connectivitycheck.gstatic.com/
 * generate_204, ...) reaches here because the node answers its DNS: send it
 * to the setup page, and it opens that by itself.
 */
static esp_err_t not_found(httpd_req_t *req, httpd_err_code_t err)
{
    const config_t *cfg = config_get();
    uint32_t ap_ip, ap_mask;
    if (cfg && cfg->network.ap_captive && network_ap_address(&ap_ip, &ap_mask)) {
        uint32_t client = web_client_ip(req);
        char ap[16], host[64] = "";
        ip_str(ap_ip, ap);
        httpd_req_get_hdr_value_str(req, "Host", host, sizeof(host));
        char *colon = strchr(host, ':');
        if (colon) *colon = '\0';
        if (client && ((client ^ ap_ip) & ap_mask) == 0 && strcmp(host, ap) != 0) {
            char location[32];
            snprintf(location, sizeof(location), "http://%s/", ap);
            httpd_resp_set_status(req, "302 Found");
            httpd_resp_set_hdr(req, "Location", location);
            httpd_resp_set_hdr(req, "Cache-Control", "no-store");
            httpd_resp_set_type(req, "text/html");
            char body[96];
            snprintf(body, sizeof(body), "<a href=\"%s\">Ghost Relay setup</a>", location);
            httpd_resp_sendstr(req, body);
            return ESP_OK;
        }
    }
    httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Not found");
    return ESP_FAIL;   /* as without a handler: close the connection */
}

void web_signal_register(httpd_handle_t server)
{
    httpd_register_err_handler(server, HTTPD_404_NOT_FOUND, not_found);
}
