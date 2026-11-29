/*
 * Outputs on the web page (docs/DESIGN.md, "Modular inputs and outputs"):
 *
 *   GET  /api/outputs          status of every output (and the universes)
 *   POST /api/outputs/test     {"channel": 1.., "value": n}  test for 30 s
 *                              {"channel": 1.., "release": true}
 *   POST /api/outputs/all-off  {"on": true} for 30 s, {"on": false} release
 *
 * Settings (kinds, levels, patch, universes) go through /api/config under
 * "outputs". Every route needs the sign-in. The work is done by the
 * application (web_server_hooks_t): this file only checks the request.
 */
#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "web_internal.h"

static const char *TAG = "web_outputs";

static bool have_outputs(httpd_req_t *req)
{
    const web_server_hooks_t *h = web_hooks();
    if (h && h->outputs_status && h->outputs_test && h->outputs_all_off) return true;
    web_send_error(req, 404, "This unit has no outputs");
    return false;
}

static void send_ok(httpd_req_t *req)
{
    cJSON *o = cJSON_CreateObject();
    if (!o) {
        web_send_error(req, 500, "Out of memory");
        return;
    }
    cJSON_AddBoolToObject(o, "ok", true);
    web_send_json(req, o, 200);
    cJSON_Delete(o);
}

static esp_err_t status_handler(httpd_req_t *req)
{
    if (!web_require_auth(req) || !have_outputs(req)) return ESP_OK;
    cJSON *o = web_hooks()->outputs_status();
    if (!o) {
        web_send_error(req, 500, "Out of memory");
        return ESP_OK;
    }
    web_send_json(req, o, 200);
    cJSON_Delete(o);
    return ESP_OK;
}

static esp_err_t test_handler(httpd_req_t *req)
{
    if (!web_require_auth(req) || !have_outputs(req)) return ESP_OK;
    cJSON *b = web_read_json(req);
    if (!b) {
        web_send_error(req, 400, "Send JSON: {\"channel\": 1, \"value\": 1}");
        return ESP_OK;
    }
    const cJSON *ch = cJSON_GetObjectItem(b, "channel");
    const cJSON *val = cJSON_GetObjectItem(b, "value");
    bool release = cJSON_IsTrue(cJSON_GetObjectItem(b, "release"));
    int32_t value = -1;
    const char *bad = NULL;
    if (!cJSON_IsNumber(ch) || ch->valuedouble < 1 || ch->valuedouble > 16) {
        bad = "channel: 1 to 16";
    } else if (!release) {
        if (!cJSON_IsNumber(val) || val->valuedouble < 0 || val->valuedouble > 65535) {
            bad = "value: 0 to 65535 (a switch: 0 off, 1 on), or \"release\": true";
        } else {
            value = (int32_t)val->valuedouble;
        }
    }
    uint8_t n = bad ? 0 : (uint8_t)(ch->valuedouble - 1);
    cJSON_Delete(b);
    if (bad) {
        web_send_error(req, 400, bad);
        return ESP_OK;
    }
    if (web_hooks()->outputs_test(n, value) != ESP_OK) {
        web_send_error(req, 400, "No such output");
        return ESP_OK;
    }
    ESP_LOGI(TAG, "Output %u test %s", n + 1, value < 0 ? "released" : "set");
    send_ok(req);
    return ESP_OK;
}

static esp_err_t all_off_handler(httpd_req_t *req)
{
    if (!web_require_auth(req) || !have_outputs(req)) return ESP_OK;
    cJSON *b = web_read_json(req);
    const cJSON *on = b ? cJSON_GetObjectItem(b, "on") : NULL;
    if (!cJSON_IsBool(on)) {
        cJSON_Delete(b);
        web_send_error(req, 400, "Send JSON: {\"on\": true} or {\"on\": false}");
        return ESP_OK;
    }
    bool set = cJSON_IsTrue(on);
    cJSON_Delete(b);
    web_hooks()->outputs_all_off(set);
    send_ok(req);
    return ESP_OK;
}

void web_outputs_register(httpd_handle_t server)
{
    const httpd_uri_t r[WEB_OUTPUTS_ROUTES] = {
        { .uri = "/api/outputs",         .method = HTTP_GET,  .handler = status_handler },
        { .uri = "/api/outputs/test",    .method = HTTP_POST, .handler = test_handler },
        { .uri = "/api/outputs/all-off", .method = HTTP_POST, .handler = all_off_handler },
    };
    for (size_t i = 0; i < sizeof(r) / sizeof(r[0]); i++) {
        httpd_register_uri_handler(server, &r[i]);
    }
}
