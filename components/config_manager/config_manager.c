#include "config_manager.h"
#include "storage_manager.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "cJSON.h"
#include "mbedtls/pkcs5.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <string.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>

static const char *TAG = "config";
static const char *CONFIG_FILE = "config.json";
static const char *CONFIG_BACKUP = "config.bak";     /* the file before the last save */
static const char *CONFIG_DAMAGED = "config.bad";    /* a file that failed to load */

#define CONFIG_FILE_MAX 8192

/* PBKDF2 work factor for new passwords. Verification of a known-good
 * credential is cached by the web server, so only logins pay this. */
#define ADMIN_PBKDF2_ITERATIONS 4096

// Global configuration
static config_t g_config;

/* g_config is changed from the web server, the USB setup and the Art-Net task:
 * s_lock (recursive) guards every read-modify-write of it. Saves are ordered
 * by s_save_lock: the document is made under s_lock and numbered, then written
 * under s_save_lock alone, and an older document never overwrites a newer one.
 * Whoever holds s_save_lock never takes s_lock, so holding s_lock across a
 * config_save() is fine. */
static SemaphoreHandle_t s_lock;
static SemaphoreHandle_t s_save_lock;
static uint32_t s_save_gen;       /* last document made (under s_lock) */
static uint32_t s_written_gen;    /* last document written (under s_save_lock) */

static config_load_result_t s_load_result = CONFIG_LOAD_NEW;
static bool s_notice_cleared;

static esp_err_t parse_json(const char *json_str, bool from_file);

static config_change_callback_t s_change_cb;
static void *s_change_ctx;

// ============================================================================
// Helpers
// ============================================================================

/* Copy a string into a fixed buffer, always terminated */
static void copy_str(char *dst, size_t dst_size, const char *src)
{
    if (!dst || dst_size == 0) return;
    if (!src) src = "";
    size_t n = strnlen(src, dst_size - 1);
    memcpy(dst, src, n);
    dst[n] = '\0';
}

/* Copy a JSON string member if present and of string type */
static bool json_get_str(const cJSON *obj, const char *key, char *dst, size_t dst_size)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (cJSON_IsString(item) && item->valuestring) {
        copy_str(dst, dst_size, item->valuestring);
        return true;
    }
    return false;
}

/* Read a JSON number member if present, clamped to [min, max] */
static bool json_get_int(const cJSON *obj, const char *key, int min, int max, int *out)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (cJSON_IsNumber(item)) {
        double v = item->valuedouble;
        if (v < min) v = min;
        if (v > max) v = max;
        *out = (int)v;
        return true;
    }
    return false;
}

static bool json_get_bool(const cJSON *obj, const char *key, bool *out)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (cJSON_IsBool(item)) {
        *out = cJSON_IsTrue(item);
        return true;
    }
    if (cJSON_IsNumber(item)) {   /* accept 0/1 too */
        *out = item->valueint != 0;
        return true;
    }
    return false;
}

static void default_names(char *ssid, size_t ssid_size, char *short_name, size_t short_size)
{
    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    if (ssid) snprintf(ssid, ssid_size, "GhostRelay-%02X%02X", mac[4], mac[5]);
    if (short_name) snprintf(short_name, short_size, "GhostRelay-%02X%02X", mac[4], mac[5]);
}

_Static_assert(DMX_MODE_DISABLED == BOARD_MODE_DISABLED && DMX_MODE_OUTPUT == BOARD_MODE_OUTPUT &&
               DMX_MODE_INPUT == BOARD_MODE_INPUT && DMX_MODE_RDM_MASTER == BOARD_MODE_RDM_MASTER &&
               DMX_MODE_RDM_RESPONDER == BOARD_MODE_RDM_RESPONDER, "board.h mode numbers");

static const char *const k_from_names[] = {"both", "wired", "network"};
static const char *const k_prec_names[] = {"highest", "wired", "network"};

const char *config_out_from_name(uint8_t from)
{
    return from <= OUT_FROM_LAST ? k_from_names[from] : "both";
}

const char *config_out_prec_name(uint8_t prec)
{
    return prec <= OUT_PREC_LAST ? k_prec_names[prec] : "highest";
}

static int name_index(const char *const *names, int n, const char *s)
{
    for (int i = 0; s && i < n; i++) {
        if (strcmp(s, names[i]) == 0) return i;
    }
    return -1;
}

/* The first DMX port that can receive, for wired DMX into the outputs (0 = none) */
static uint8_t first_input_port(void)
{
    for (int p = 1; p <= CONFIG_DMX_PORTS; p++) {
        if (board_port_mode_allowed(p, DMX_MODE_INPUT) || board_port_mode_allowed(p, DMX_MODE_RDM_RESPONDER)) {
            return (uint8_t)p;
        }
    }
    return 0;
}

/* Output universe defaults: Art-Net 0 (0:0:0), sACN 1, wired DMX from the
 * first input port, merged with the network */
static void out_universe_defaults(out_universe_config_t *u)
{
    memset(u, 0, sizeof(*u));
    u->from = OUT_FROM_BOTH;
    u->wired_port = first_input_port();
    u->precedence = OUT_PREC_HIGHEST;
    u->protocol_mode = PROTOCOL_MERGE_BOTH;
    u->merge_mode = MERGE_MODE_HTP;
    u->artnet = 0;
    u->sacn = 1;
}

static void outputs_defaults(config_t *c)
{
    output_engine_defaults(&c->outputs.engine, board_output_count());
    memset(&c->outputs.patch, 0, sizeof(c->outputs.patch));
    c->outputs.patch.mode = OUTPUT_PATCH_CONSECUTIVE;
    c->outputs.patch.start = 1;
    memset(c->outputs.name, 0, sizeof(c->outputs.name));
    out_universe_defaults(&c->outputs.universe);
}

// Default configuration
static void config_set_defaults_into(config_t *c)
{
    memset(c, 0, sizeof(*c));

    // Network defaults
    c->network.mode = NET_MODE_AUTO;
    c->network.ap_always = false;
    c->network.eth_use_static_ip = false;
    copy_str(c->network.eth_static_ip, sizeof(c->network.eth_static_ip), "192.168.1.100");
    copy_str(c->network.eth_gateway, sizeof(c->network.eth_gateway), "192.168.1.1");
    copy_str(c->network.eth_netmask, sizeof(c->network.eth_netmask), "255.255.255.0");
    c->network.wifi_profile_count = 0;
    copy_str(c->network.ap_password, sizeof(c->network.ap_password), CONFIG_DEFAULT_AP_PASSWORD);
    c->network.ap_channel = 1;
    c->network.ap_captive = true;

    for (int i = 0; i < CONFIG_DMX_PORTS; i++) {
        c->ports[i].mode = (dmx_mode_t)board_hw()->dmx[i].default_mode;
    }

    c->merge.timeout_seconds = CONFIG_MERGE_TIMEOUT_DEFAULT;
    outputs_defaults(c);

    default_names(c->network.ap_ssid, sizeof(c->network.ap_ssid),
                  c->node_info.short_name, sizeof(c->node_info.short_name));
    copy_str(c->node_info.long_name, sizeof(c->node_info.long_name),
             "Ghost Relay DMX/Art-Net/sACN relay node");
    c->node_info.allow_ip_prog = true;
    c->node_info.led_brightness = 100;
}

#define CLAMP_FIELD(field, lo, hi, def) do {                              \
        if ((int)(field) < (int)(lo) || (int)(field) > (int)(hi)) {      \
            ESP_LOGW(TAG, #field " = %d out of range, using %d",          \
                     (int)(field), (int)(def));                           \
            (field) = (def);                                              \
            changed = true;                                               \
        }                                                                 \
    } while (0)

bool config_parse_ipv4(const char *s, uint32_t *out)
{
    if (!s) return false;
    uint8_t b[4];
    for (int i = 0; i < 4; i++) {
        if (!isdigit((unsigned char)*s)) return false;
        int v = 0, digits = 0;
        while (isdigit((unsigned char)*s)) {
            v = v * 10 + (*s++ - '0');
            if (++digits > 3 || v > 255) return false;
        }
        b[i] = (uint8_t)v;
        if (i < 3 && *s++ != '.') return false;
    }
    if (*s) return false;
    memcpy(out, b, 4);   /* the bytes in wire order = network byte order */
    return true;
}

static bool sanitize_port(port_config_t *p, int index)
{
    bool changed = false;
    CLAMP_FIELD(p->mode, DMX_MODE_DISABLED, DMX_MODE_RDM_RESPONDER, board_hw()->dmx[index].default_mode);
#if !CONFIG_NODE_RDM
    if (p->mode == DMX_MODE_RDM_RESPONDER) { p->mode = DMX_MODE_INPUT; changed = true; }
#endif
    /* Ports never send DMX: an old DMX output or RDM controller setting, or
     * any mode the board does not allow, becomes the board's default */
    if (!board_port_mode_allowed(index + 1, p->mode)) {
        p->mode = (dmx_mode_t)board_hw()->dmx[index].default_mode;
#if !CONFIG_NODE_RDM
        if (p->mode == DMX_MODE_RDM_RESPONDER) p->mode = DMX_MODE_INPUT;
#endif
        changed = true;
    }
    return changed;
}

static void terminate(char *s, size_t size)
{
    s[size - 1] = '\0';
}

static bool sanitize_outputs(config_t *c)
{
    bool changed = false;
    uint8_t n = board_output_count();
    if (c->outputs.engine.count != n) {
        c->outputs.engine.count = n;   /* the hardware decides */
        changed = true;
    }
    changed |= output_engine_sanitize(&c->outputs.engine);
    changed |= output_patch_sanitize(&c->outputs.patch, &c->outputs.engine);
    for (int i = 0; i < OUTPUT_MAX; i++) terminate(c->outputs.name[i], sizeof(c->outputs.name[i]));
    out_universe_config_t *u = &c->outputs.universe;
    CLAMP_FIELD(u->from, OUT_FROM_BOTH, OUT_FROM_LAST, OUT_FROM_BOTH);
    CLAMP_FIELD(u->precedence, OUT_PREC_HIGHEST, OUT_PREC_LAST, OUT_PREC_HIGHEST);
    CLAMP_FIELD(u->protocol_mode, PROTOCOL_ARTNET_ONLY, PROTOCOL_MERGE_BOTH, PROTOCOL_MERGE_BOTH);
    CLAMP_FIELD(u->merge_mode, MERGE_MODE_HTP, MERGE_MODE_LTP, MERGE_MODE_HTP);
    CLAMP_FIELD(u->artnet, 0, CONFIG_ARTNET_UNIVERSE_MAX, 0);
    CLAMP_FIELD(u->sacn, CONFIG_SACN_UNIVERSE_MIN, CONFIG_SACN_UNIVERSE_MAX, 1);
    /* wired DMX: an input-capable port of this board, or none */
    if (u->wired_port > CONFIG_DMX_PORTS ||
        (u->wired_port && !board_port_mode_allowed(u->wired_port, DMX_MODE_INPUT) &&
         !board_port_mode_allowed(u->wired_port, DMX_MODE_RDM_RESPONDER))) {
        u->wired_port = 0;
        changed = true;
    }
    if (u->from == OUT_FROM_WIRED && !u->wired_port) {
        u->from = OUT_FROM_BOTH;
        changed = true;
    }
#if !CONFIG_NODE_SACN
    if (u->protocol_mode != PROTOCOL_ARTNET_ONLY) {
        u->protocol_mode = PROTOCOL_ARTNET_ONLY;
        changed = true;
    }
#endif
    return changed;
}

static bool is_hex(const char *s, size_t len)
{
    if (strlen(s) != len) return false;
    for (size_t i = 0; i < len; i++) {
        if (!isxdigit((unsigned char)s[i])) return false;
    }
    return true;
}

bool config_sanitize(config_t *c)
{
    bool changed = false;

    terminate(c->network.eth_static_ip, sizeof(c->network.eth_static_ip));
    terminate(c->network.eth_gateway, sizeof(c->network.eth_gateway));
    terminate(c->network.eth_netmask, sizeof(c->network.eth_netmask));
    terminate(c->network.ap_ssid, sizeof(c->network.ap_ssid));
    terminate(c->network.ap_password, sizeof(c->network.ap_password));
    terminate(c->node_info.short_name, sizeof(c->node_info.short_name));
    terminate(c->node_info.long_name, sizeof(c->node_info.long_name));

    if (c->network.wifi_profile_count > CONFIG_WIFI_PROFILES_MAX) {
        c->network.wifi_profile_count = CONFIG_WIFI_PROFILES_MAX;
        changed = true;
    }
    for (int i = 0; i < CONFIG_WIFI_PROFILES_MAX; i++) {
        config_wifi_profile_t *wp = &c->network.wifi_profiles[i];
        terminate(wp->ssid, sizeof(wp->ssid));
        terminate(wp->password, sizeof(wp->password));
        terminate(wp->static_ip, sizeof(wp->static_ip));
        terminate(wp->gateway, sizeof(wp->gateway));
        terminate(wp->netmask, sizeof(wp->netmask));
    }
    /* Drop profiles with an empty SSID */
    int n = 0;
    for (int i = 0; i < c->network.wifi_profile_count; i++) {
        if (c->network.wifi_profiles[i].ssid[0] != '\0') {
            if (n != i) c->network.wifi_profiles[n] = c->network.wifi_profiles[i];
            n++;
        } else {
            changed = true;
        }
    }
    c->network.wifi_profile_count = n;

    CLAMP_FIELD(c->network.mode, NET_MODE_AUTO, NET_MODE_LAST, NET_MODE_AUTO);
#if !CONFIG_NODE_ETHERNET
    if (c->network.mode == NET_MODE_ETHERNET) {
        c->network.mode = NET_MODE_AUTO;   /* no Ethernet built in: Wi-Fi, else own AP */
        changed = true;
    }
#endif
    CLAMP_FIELD(c->network.ap_channel, 1, 13, 1);
    if (c->network.ap_ssid[0] == '\0') {
        default_names(c->network.ap_ssid, sizeof(c->network.ap_ssid), NULL, 0);
        changed = true;
    }
    size_t pw = strlen(c->network.ap_password);
    if (pw > 0 && pw < 8) {
        ESP_LOGW(TAG, "AP password shorter than 8 characters (WPA2 minimum), using default");
        copy_str(c->network.ap_password, sizeof(c->network.ap_password), CONFIG_DEFAULT_AP_PASSWORD);
        changed = true;
    }

    for (int i = 0; i < CONFIG_DMX_PORTS; i++) {
        changed |= sanitize_port(&c->ports[i], i);
    }

    changed |= sanitize_outputs(c);

    CLAMP_FIELD(c->merge.timeout_seconds, 1, 60, CONFIG_MERGE_TIMEOUT_DEFAULT);
    CLAMP_FIELD(c->node_info.led_brightness, 0, 100, 100);

    if (c->node_info.short_name[0] == '\0') {
        default_names(NULL, 0, c->node_info.short_name, sizeof(c->node_info.short_name));
        changed = true;
    }

    /* A damaged credential would lock everyone out: drop it, which puts the
     * web UI back into first-run setup. */
    terminate(c->security.admin_hash, sizeof(c->security.admin_hash));
    terminate(c->security.admin_salt, sizeof(c->security.admin_salt));
    if (c->security.admin_hash[0] != '\0' &&
        (!is_hex(c->security.admin_hash, CONFIG_ADMIN_HASH_HEX) ||
         !is_hex(c->security.admin_salt, CONFIG_ADMIN_SALT_HEX) ||
         c->security.admin_iterations < 1000 || c->security.admin_iterations > 100000)) {
        ESP_LOGW(TAG, "Stored admin credential is invalid, web setup required");
        memset(&c->security, 0, sizeof(c->security));
        changed = true;
    }
    if (c->security.admin_hash[0] != '\0' && c->security.no_login) {
        c->security.no_login = false;   /* a stored password wins */
        changed = true;
    }
    return changed;
}

void config_lock(void)
{
    if (s_lock) xSemaphoreTakeRecursive(s_lock, portMAX_DELAY);
}

void config_unlock(void)
{
    if (s_lock) xSemaphoreGiveRecursive(s_lock);
}

config_t *config_snapshot(void)
{
    config_t *c = malloc(sizeof(config_t));
    if (!c) return NULL;
    config_lock();
    config_sanitize(&g_config);
    memcpy(c, &g_config, sizeof(config_t));
    config_unlock();
    return c;
}

esp_err_t config_init(void)
{
    if (!s_lock) s_lock = xSemaphoreCreateRecursiveMutex();
    if (!s_save_lock) s_save_lock = xSemaphoreCreateMutex();
    if (!s_lock || !s_save_lock) return ESP_ERR_NO_MEM;
    config_lock();
    config_set_defaults_into(&g_config);
    config_unlock();
    ESP_LOGI(TAG, "Configuration initialized with defaults");
    return ESP_OK;
}

/* Read and apply one settings file. ESP_ERR_NOT_FOUND if it isn't there. */
static esp_err_t load_file(const char *name)
{
    if (!storage_file_exists(name)) return ESP_ERR_NOT_FOUND;

    char *buffer = malloc(CONFIG_FILE_MAX);
    if (!buffer) return ESP_ERR_NO_MEM;
    size_t size = CONFIG_FILE_MAX;
    esp_err_t ret = storage_read_file(name, buffer, &size);
    if (ret == ESP_OK) {
        ret = parse_json(buffer, true);
    }
    free(buffer);
    return ret;
}

/*
 * config.json, or if that is damaged or missing the copy from before the last
 * save (config.bak), or factory settings. A damaged config.json is kept as
 * config.bad for a look later and never becomes the backup.
 */
esp_err_t config_load(void)
{
    config_lock();
    esp_err_t ret = load_file(CONFIG_FILE);
    if (ret == ESP_OK) {
        s_load_result = CONFIG_LOAD_OK;
        ESP_LOGI(TAG, "Config loaded from storage");
        config_unlock();
        return ESP_OK;
    }
    if (ret == ESP_ERR_NO_MEM) {
        config_unlock();
        return ret;    /* nothing wrong with the file: don't touch it */
    }

    bool damaged = ret != ESP_ERR_NOT_FOUND;
    if (damaged) {
        ESP_LOGE(TAG, "Config file is damaged, keeping it as %s", CONFIG_DAMAGED);
        config_set_defaults_into(&g_config);   /* parse_json() leaves it alone on failure */
        if (storage_rename_file(CONFIG_FILE, CONFIG_DAMAGED) != ESP_OK) {
            storage_delete_file(CONFIG_FILE);
        }
    }

    ret = load_file(CONFIG_BACKUP);
    if (ret == ESP_OK) {
        ESP_LOGW(TAG, "Config restored from the copy before the last save");
        s_load_result = CONFIG_LOAD_FROM_BACKUP;
    } else {
        config_set_defaults_into(&g_config);
        if (damaged || ret != ESP_ERR_NOT_FOUND) {
            ESP_LOGE(TAG, "No readable settings, using factory settings");
            s_load_result = CONFIG_LOAD_RESET;
        } else {
            ESP_LOGW(TAG, "Config file not found, using defaults");
            s_load_result = CONFIG_LOAD_NEW;
        }
    }
    /* config.json is gone now, so this save leaves config.bak as it is */
    ret = config_save();
    config_unlock();
    return ret;
}

esp_err_t config_save(void)
{
    char *json_str = NULL;
    config_lock();
    esp_err_t ret = config_to_json(&json_str);
    uint32_t gen = ++s_save_gen;
    config_unlock();
    if (ret != ESP_OK || json_str == NULL) {
        free(json_str);
        ESP_LOGE(TAG, "Failed to serialize config");
        return ESP_FAIL;
    }

    xSemaphoreTake(s_save_lock, portMAX_DELAY);
    if ((int32_t)(gen - s_written_gen) <= 0) {
        ret = ESP_OK;    /* a later save already wrote these settings */
    } else {
        ret = storage_replace_file(CONFIG_FILE, CONFIG_BACKUP, json_str, strlen(json_str));
        if (ret == ESP_OK) s_written_gen = gen;
    }
    xSemaphoreGive(s_save_lock);
    free(json_str);

    if (ret == ESP_OK) {
        ESP_LOGI(TAG, "Config saved to storage");
    }
    return ret;
}

config_t* config_get(void)
{
    return &g_config;
}

esp_err_t config_reset_to_defaults(void)
{
    config_lock();
    config_set_defaults_into(&g_config);
    esp_err_t err = config_save();
    config_unlock();
    /* The old settings (passwords included) go too */
    if (storage_file_exists(CONFIG_BACKUP)) storage_delete_file(CONFIG_BACKUP);
    if (storage_file_exists(CONFIG_DAMAGED)) storage_delete_file(CONFIG_DAMAGED);
    return err;
}

config_load_result_t config_load_result(void)
{
    return s_load_result;
}

const char *config_boot_notice(void)
{
    if (s_notice_cleared) return NULL;
    if (storage_was_formatted()) {
        return "The settings storage could not be read at start-up and was erased: "
               "the node is on factory settings and its scenes are gone.";
    }
    switch (s_load_result) {
        case CONFIG_LOAD_FROM_BACKUP:
            return "The settings file was damaged or missing at start-up, so the copy from "
                   "before the last change was used. Check the last change you made.";
        case CONFIG_LOAD_RESET:
            return "The settings file was damaged at start-up and there was no good copy: "
                   "the node is on factory settings.";
        default:
            return NULL;
    }
}

void config_boot_notice_clear(void)
{
    s_notice_cleared = true;
}

// ============================================================================
// Admin password
// ============================================================================

static void to_hex(const uint8_t *in, size_t len, char *out)
{
    static const char digits[] = "0123456789abcdef";
    for (size_t i = 0; i < len; i++) {
        out[2 * i] = digits[in[i] >> 4];
        out[2 * i + 1] = digits[in[i] & 0x0F];
    }
    out[2 * len] = '\0';
}

static esp_err_t derive(const char *password, const char *salt_hex, uint32_t iterations,
                        char out_hex[CONFIG_ADMIN_HASH_HEX + 1])
{
    uint8_t key[CONFIG_ADMIN_HASH_HEX / 2];
    int rc = mbedtls_pkcs5_pbkdf2_hmac_ext(MBEDTLS_MD_SHA256,
                                           (const unsigned char *)password, strlen(password),
                                           (const unsigned char *)salt_hex, strlen(salt_hex),
                                           iterations, sizeof(key), key);
    if (rc != 0) {
        ESP_LOGE(TAG, "PBKDF2 failed: -0x%04x", (unsigned)-rc);
        return ESP_FAIL;
    }
    to_hex(key, sizeof(key), out_hex);
    memset(key, 0, sizeof(key));
    return ESP_OK;
}

bool config_admin_password_set(void)
{
    return g_config.security.admin_hash[0] != '\0';
}

bool config_setup_done(void)
{
    return config_admin_password_set() || g_config.security.no_login;
}

bool config_login_required(void)
{
    return config_admin_password_set() && !g_config.security.no_login;
}

esp_err_t config_set_no_login(void)
{
    config_lock();
    memset(&g_config.security, 0, sizeof(g_config.security));
    g_config.security.no_login = true;
    config_unlock();
    return config_save();
}

esp_err_t config_set_admin_password(const char *password)
{
    if (!password) return ESP_ERR_INVALID_ARG;
    size_t len = strlen(password);
    if (len < 8 || len > 63) return ESP_ERR_INVALID_ARG;

    uint8_t salt[CONFIG_ADMIN_SALT_HEX / 2];
    esp_fill_random(salt, sizeof(salt));
    char salt_hex[CONFIG_ADMIN_SALT_HEX + 1];
    to_hex(salt, sizeof(salt), salt_hex);

    char hash_hex[CONFIG_ADMIN_HASH_HEX + 1];
    esp_err_t err = derive(password, salt_hex, ADMIN_PBKDF2_ITERATIONS, hash_hex);
    if (err != ESP_OK) return err;

    config_lock();   /* after the slow part */
    copy_str(g_config.security.admin_salt, sizeof(g_config.security.admin_salt), salt_hex);
    copy_str(g_config.security.admin_hash, sizeof(g_config.security.admin_hash), hash_hex);
    g_config.security.admin_iterations = ADMIN_PBKDF2_ITERATIONS;
    g_config.security.no_login = false;
    config_unlock();
    return config_save();
}

bool config_check_admin_password(const char *password)
{
    if (!password) return false;
    /* A copy, so the slow derive runs without the lock */
    char salt[sizeof(g_config.security.admin_salt)];
    char stored[sizeof(g_config.security.admin_hash)];
    config_lock();
    bool set = config_admin_password_set();
    memcpy(salt, g_config.security.admin_salt, sizeof(salt));
    memcpy(stored, g_config.security.admin_hash, sizeof(stored));
    uint32_t iterations = g_config.security.admin_iterations;
    config_unlock();
    if (!set) return false;

    char hash_hex[CONFIG_ADMIN_HASH_HEX + 1];
    if (derive(password, salt, iterations, hash_hex) != ESP_OK) {
        return false;
    }
    uint8_t diff = 0;
    for (size_t i = 0; i < CONFIG_ADMIN_HASH_HEX; i++) {
        diff |= (uint8_t)(hash_hex[i] ^ stored[i]);
    }
    return diff == 0;
}

void config_register_change_callback(config_change_callback_t cb, void *user_data)
{
    s_change_ctx = user_data;
    s_change_cb = cb;
}

void config_notify_changed(void)
{
    config_change_callback_t cb = s_change_cb;
    if (cb) {
        cb(s_change_ctx);
    }
}

// ============================================================================
// JSON
// ============================================================================

static cJSON *outputs_to_json(const config_t *c)
{
    cJSON *o = cJSON_CreateObject();
    if (!o) return NULL;
    const output_engine_config_t *e = &c->outputs.engine;
    const output_patch_t *pt = &c->outputs.patch;
    const out_universe_config_t *u = &c->outputs.universe;
    cJSON_AddNumberToObject(o, "count", e->count);
    cJSON_AddNumberToObject(o, "surge_ms", e->surge_ms);
    cJSON *ux = cJSON_AddObjectToObject(o, "universe");
    if (ux) {
        cJSON_AddNumberToObject(ux, "artnet", u->artnet);
        cJSON_AddNumberToObject(ux, "sacn", u->sacn);
        cJSON_AddNumberToObject(ux, "protocol_mode", u->protocol_mode);
        cJSON_AddNumberToObject(ux, "merge_mode", u->merge_mode);
        cJSON_AddStringToObject(ux, "from", config_out_from_name(u->from));
        cJSON_AddNumberToObject(ux, "wired_port", u->wired_port);
        cJSON_AddStringToObject(ux, "precedence", config_out_prec_name(u->precedence));
    }
    cJSON *patch = cJSON_AddObjectToObject(o, "patch");
    if (patch) {
        cJSON_AddStringToObject(patch, "mode", pt->mode == OUTPUT_PATCH_CUSTOM ? "custom" : "consecutive");
        cJSON_AddNumberToObject(patch, "start", pt->start);
        cJSON *cu = cJSON_AddArrayToObject(patch, "custom");
        for (int i = 0; cu && i < e->count; i++) cJSON_AddItemToArray(cu, cJSON_CreateNumber(pt->custom[i]));
    }
    cJSON *chs = cJSON_AddArrayToObject(o, "channels");
    for (int i = 0; chs && i < e->count; i++) {
        const output_channel_config_t *ch = &e->ch[i];
        cJSON *x = cJSON_CreateObject();
        if (!x) break;
        cJSON_AddStringToObject(x, "name", c->outputs.name[i]);
        cJSON_AddStringToObject(x, "kind", output_kind_name(ch->kind));
        cJSON_AddStringToObject(x, "loss", output_loss_name(ch->loss));
        cJSON_AddNumberToObject(x, "on_level", ch->on_level);
        cJSON_AddNumberToObject(x, "off_level", ch->off_level);
        cJSON_AddNumberToObject(x, "min_ms", ch->min_ms);
        cJSON_AddBoolToObject(x, "wide", ch->wide);
        cJSON_AddNumberToObject(x, "range_min", ch->range_min);
        cJSON_AddNumberToObject(x, "range_max", ch->range_max);
        cJSON_AddNumberToObject(x, "loss_value", ch->loss_value);
        cJSON_AddItemToArray(chs, x);
    }
    return o;
}

static void universe_from_json(const cJSON *x, out_universe_config_t *u)
{
    int v;
    if (!cJSON_IsObject(x)) return;
    if (json_get_int(x, "artnet", 0, CONFIG_ARTNET_UNIVERSE_MAX, &v)) u->artnet = (uint16_t)v;
    if (json_get_int(x, "sacn", CONFIG_SACN_UNIVERSE_MIN, CONFIG_SACN_UNIVERSE_MAX, &v)) u->sacn = (uint16_t)v;
    if (json_get_int(x, "protocol_mode", PROTOCOL_ARTNET_ONLY, PROTOCOL_MERGE_BOTH, &v)) u->protocol_mode = (uint8_t)v;
    if (json_get_int(x, "merge_mode", MERGE_MODE_HTP, MERGE_MODE_LTP, &v)) u->merge_mode = (uint8_t)v;
    if (json_get_int(x, "wired_port", 0, CONFIG_DMX_PORTS, &v)) u->wired_port = (uint8_t)v;
    const cJSON *f = cJSON_GetObjectItemCaseSensitive(x, "from");
    int k = cJSON_IsString(f) ? name_index(k_from_names, OUT_FROM_LAST + 1, f->valuestring) : -1;
    if (k >= 0) u->from = (uint8_t)k;
    const cJSON *pr = cJSON_GetObjectItemCaseSensitive(x, "precedence");
    k = cJSON_IsString(pr) ? name_index(k_prec_names, OUT_PREC_LAST + 1, pr->valuestring) : -1;
    if (k >= 0) u->precedence = (uint8_t)k;
}

/* "outputs" from JSON: partial documents change only what they name; the
 * "channels" and "custom" lists go by position. Stage 1 files had a list of
 * four "universes" and a universe per patch entry: the patch's universe is
 * taken as the output universe, and custom entries on another universe
 * become "not patched". */
static void outputs_from_json(const cJSON *o, config_t *c)
{
    if (!cJSON_IsObject(o)) return;
    int v;
    output_engine_config_t *e = &c->outputs.engine;
    output_patch_t *pt = &c->outputs.patch;
    if (json_get_int(o, "surge_ms", 0, OUTPUT_SURGE_MS_MAX, &v)) e->surge_ms = (uint16_t)v;
    const cJSON *patch = cJSON_GetObjectItemCaseSensitive(o, "patch");
    int old_universe = 1;   /* Stage 1: the universe the patch followed */
    if (cJSON_IsObject(patch)) {
        const cJSON *m = cJSON_GetObjectItemCaseSensitive(patch, "mode");
        if (cJSON_IsString(m)) {
            if (strcmp(m->valuestring, "custom") == 0) pt->mode = OUTPUT_PATCH_CUSTOM;
            else if (strcmp(m->valuestring, "consecutive") == 0) pt->mode = OUTPUT_PATCH_CONSECUTIVE;
        }
        json_get_int(patch, "universe", 1, 4, &old_universe);
        if (json_get_int(patch, "start", 1, 512, &v)) pt->start = (uint16_t)v;
        const cJSON *cu = cJSON_GetObjectItemCaseSensitive(patch, "custom");
        int i = 0;
        const cJSON *x;
        cJSON_ArrayForEach(x, cu) {
            if (i >= OUTPUT_MAX) break;
            if (cJSON_IsNumber(x)) {
                if (x->valuedouble >= 0 && x->valuedouble <= 512) pt->custom[i] = (uint16_t)x->valueint;
            } else if (cJSON_IsObject(x)) {
                int uni = 0;
                json_get_int(x, "universe", 0, 4, &uni);
                if (uni != old_universe) pt->custom[i] = 0;
                else if (json_get_int(x, "address", 0, 512, &v)) pt->custom[i] = (uint16_t)v;
            }
            i++;
        }
    }
    const cJSON *chs = cJSON_GetObjectItemCaseSensitive(o, "channels");
    int i = 0;
    const cJSON *x;
    cJSON_ArrayForEach(x, chs) {
        if (i >= OUTPUT_MAX) break;
        output_channel_config_t *ch = &e->ch[i];
        json_get_str(x, "name", c->outputs.name[i], sizeof(c->outputs.name[i]));
        const cJSON *k = cJSON_GetObjectItemCaseSensitive(x, "kind");
        if (cJSON_IsString(k) && output_kind_from_name(k->valuestring) >= 0) ch->kind = (uint8_t)output_kind_from_name(k->valuestring);
        const cJSON *l = cJSON_GetObjectItemCaseSensitive(x, "loss");
        if (cJSON_IsString(l) && output_loss_from_name(l->valuestring) >= 0) ch->loss = (uint8_t)output_loss_from_name(l->valuestring);
        if (json_get_int(x, "on_level", 1, 255, &v)) ch->on_level = (uint8_t)v;
        if (json_get_int(x, "off_level", 0, 254, &v)) ch->off_level = (uint8_t)v;
        if (json_get_int(x, "min_ms", 0, OUTPUT_MIN_MS_MAX, &v)) ch->min_ms = (uint16_t)v;
        json_get_bool(x, "wide", &ch->wide);
        if (json_get_int(x, "range_min", 0, 65535, &v)) ch->range_min = (uint16_t)v;
        if (json_get_int(x, "range_max", 0, 65535, &v)) ch->range_max = (uint16_t)v;
        if (json_get_int(x, "loss_value", 0, 65535, &v)) ch->loss_value = (uint16_t)v;
        i++;
    }
    const cJSON *u = cJSON_GetObjectItemCaseSensitive(o, "universe");
    if (cJSON_IsObject(u)) {
        universe_from_json(u, &c->outputs.universe);
    } else {
        const cJSON *us = cJSON_GetObjectItemCaseSensitive(o, "universes");
        universe_from_json(cJSON_GetArrayItem(us, old_universe - 1), &c->outputs.universe);
    }
}

static esp_err_t to_json(char **json_str)
{
    *json_str = NULL;
    cJSON *root = cJSON_CreateObject();
    if (root == NULL) {
        return ESP_FAIL;
    }

    cJSON_AddNumberToObject(root, "version", CONFIG_FILE_VERSION);

    // Network
    cJSON *network = cJSON_AddObjectToObject(root, "network");
    if (network) {
        cJSON_AddNumberToObject(network, "mode", g_config.network.mode);
        cJSON_AddBoolToObject(network, "ap_always", g_config.network.ap_always);
        cJSON_AddBoolToObject(network, "eth_use_static_ip", g_config.network.eth_use_static_ip);
        cJSON_AddStringToObject(network, "eth_static_ip", g_config.network.eth_static_ip);
        cJSON_AddStringToObject(network, "eth_gateway", g_config.network.eth_gateway);
        cJSON_AddStringToObject(network, "eth_netmask", g_config.network.eth_netmask);
        cJSON_AddStringToObject(network, "ap_ssid", g_config.network.ap_ssid);
        cJSON_AddStringToObject(network, "ap_password", g_config.network.ap_password);
        cJSON_AddNumberToObject(network, "ap_channel", g_config.network.ap_channel);
        cJSON_AddBoolToObject(network, "ap_captive", g_config.network.ap_captive);

        cJSON *profiles = cJSON_AddArrayToObject(network, "wifi_profiles");
        for (int i = 0; profiles && i < g_config.network.wifi_profile_count; i++) {
            const config_wifi_profile_t *wp = &g_config.network.wifi_profiles[i];
            cJSON *profile = cJSON_CreateObject();
            if (!profile) break;
            cJSON_AddStringToObject(profile, "ssid", wp->ssid);
            cJSON_AddStringToObject(profile, "password", wp->password);
            cJSON_AddNumberToObject(profile, "priority", wp->priority);
            cJSON_AddBoolToObject(profile, "use_static_ip", wp->use_static_ip);
            cJSON_AddStringToObject(profile, "static_ip", wp->static_ip);
            cJSON_AddStringToObject(profile, "gateway", wp->gateway);
            cJSON_AddStringToObject(profile, "netmask", wp->netmask);
            cJSON_AddItemToArray(profiles, profile);
        }
    }

    for (int i = 0; i < CONFIG_DMX_PORTS; i++) {
        char key[8];
        snprintf(key, sizeof(key), "port%d", i + 1);
        cJSON *po = cJSON_AddObjectToObject(root, key);
        if (po) cJSON_AddNumberToObject(po, "mode", g_config.ports[i].mode);
    }

    cJSON *merge = cJSON_AddObjectToObject(root, "merge");
    if (merge) {
        cJSON_AddNumberToObject(merge, "timeout_seconds", g_config.merge.timeout_seconds);
    }

    cJSON *outs = outputs_to_json(&g_config);
    if (outs) cJSON_AddItemToObject(root, "outputs", outs);

    cJSON *node_info = cJSON_AddObjectToObject(root, "node_info");
    if (node_info) {
        cJSON_AddStringToObject(node_info, "short_name", g_config.node_info.short_name);
        cJSON_AddStringToObject(node_info, "long_name", g_config.node_info.long_name);
        cJSON_AddBoolToObject(node_info, "allow_ip_prog", g_config.node_info.allow_ip_prog);
        cJSON_AddNumberToObject(node_info, "led_brightness", g_config.node_info.led_brightness);
    }

    if (g_config.security.admin_hash[0] != '\0') {
        cJSON *security = cJSON_AddObjectToObject(root, "security");
        if (security) {
            cJSON_AddStringToObject(security, "admin_hash", g_config.security.admin_hash);
            cJSON_AddStringToObject(security, "admin_salt", g_config.security.admin_salt);
            cJSON_AddNumberToObject(security, "admin_iterations", g_config.security.admin_iterations);
        }
    } else if (g_config.security.no_login) {
        cJSON *security = cJSON_AddObjectToObject(root, "security");
        if (security) cJSON_AddBoolToObject(security, "no_login", true);
    }

    *json_str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);

    return (*json_str != NULL) ? ESP_OK : ESP_FAIL;
}

esp_err_t config_to_json(char **json_str)
{
    config_lock();
    esp_err_t err = to_json(json_str);
    config_unlock();
    return err;
}

/*
 * Applies a (possibly partial) JSON document on top of the current
 * configuration. Parsing happens into a copy, which is sanitised and then
 * swapped in, so a bad document never leaves a half-applied configuration.
 */
static esp_err_t parse_json(const char *json_str, bool from_file)
{
    if (!json_str) return ESP_ERR_INVALID_ARG;
    cJSON *root = cJSON_Parse(json_str);
    if (!cJSON_IsObject(root)) {
        ESP_LOGE(TAG, "JSON parse error");
        cJSON_Delete(root);
        return ESP_FAIL;
    }

    config_t *c = malloc(sizeof(config_t));
    if (!c) {
        cJSON_Delete(root);
        return ESP_ERR_NO_MEM;
    }
    /* Held until the result is swapped in: a change made meanwhile by
     * another task would otherwise be overwritten with the old value */
    config_lock();
    memcpy(c, &g_config, sizeof(config_t));
    int v;

    const cJSON *network = cJSON_GetObjectItemCaseSensitive(root, "network");
    if (cJSON_IsObject(network)) {
        if (json_get_int(network, "mode", NET_MODE_AUTO, NET_MODE_LAST, &v)) {
            c->network.mode = (uint8_t)v;
        } else {
            /* Files from before "mode": Ethernet switched off meant WiFi only */
            bool use_eth = true;
            if (json_get_bool(network, "use_ethernet", &use_eth) && !use_eth) {
                c->network.mode = NET_MODE_WIFI;
            }
        }
        json_get_bool(network, "ap_always", &c->network.ap_always);
        json_get_bool(network, "eth_use_static_ip", &c->network.eth_use_static_ip);
        json_get_str(network, "eth_static_ip", c->network.eth_static_ip, sizeof(c->network.eth_static_ip));
        json_get_str(network, "eth_gateway", c->network.eth_gateway, sizeof(c->network.eth_gateway));
        json_get_str(network, "eth_netmask", c->network.eth_netmask, sizeof(c->network.eth_netmask));
        json_get_str(network, "ap_ssid", c->network.ap_ssid, sizeof(c->network.ap_ssid));
        json_get_str(network, "ap_password", c->network.ap_password, sizeof(c->network.ap_password));
        if (json_get_int(network, "ap_channel", 1, 13, &v)) c->network.ap_channel = v;
        json_get_bool(network, "ap_captive", &c->network.ap_captive);

        const cJSON *profiles = cJSON_GetObjectItemCaseSensitive(network, "wifi_profiles");
        if (cJSON_IsArray(profiles)) {
            config_wifi_profile_t old[CONFIG_WIFI_PROFILES_MAX];
            int old_count = g_config.network.wifi_profile_count;
            if (old_count > CONFIG_WIFI_PROFILES_MAX) old_count = CONFIG_WIFI_PROFILES_MAX;
            memcpy(old, g_config.network.wifi_profiles, sizeof(old));

            memset(c->network.wifi_profiles, 0, sizeof(c->network.wifi_profiles));
            int count = 0;
            const cJSON *profile;
            cJSON_ArrayForEach(profile, profiles) {
                if (count >= CONFIG_WIFI_PROFILES_MAX) break;
                if (!cJSON_IsObject(profile)) continue;
                config_wifi_profile_t *wp = &c->network.wifi_profiles[count];
                if (!json_get_str(profile, "ssid", wp->ssid, sizeof(wp->ssid)) || wp->ssid[0] == '\0') {
                    memset(wp, 0, sizeof(*wp));
                    continue;
                }
                bool dup = false;   /* one entry per network name */
                for (int i = 0; i < count; i++) {
                    if (strcmp(c->network.wifi_profiles[i].ssid, wp->ssid) == 0) dup = true;
                }
                if (dup) {
                    memset(wp, 0, sizeof(*wp));
                    continue;
                }
                /* The web UI never receives stored passwords; a profile sent
                 * without one keeps the password saved for that SSID. */
                if (!json_get_str(profile, "password", wp->password, sizeof(wp->password))) {
                    for (int i = 0; i < old_count; i++) {
                        if (strcmp(old[i].ssid, wp->ssid) == 0) {
                            copy_str(wp->password, sizeof(wp->password), old[i].password);
                            break;
                        }
                    }
                }
                if (json_get_int(profile, "priority", 0, 255, &v)) wp->priority = v;
                json_get_bool(profile, "use_static_ip", &wp->use_static_ip);
                json_get_str(profile, "static_ip", wp->static_ip, sizeof(wp->static_ip));
                json_get_str(profile, "gateway", wp->gateway, sizeof(wp->gateway));
                json_get_str(profile, "netmask", wp->netmask, sizeof(wp->netmask));
                count++;
            }
            c->network.wifi_profile_count = count;
        }
    }

    for (int i = 0; i < CONFIG_DMX_PORTS; i++) {
        char key[8];
        snprintf(key, sizeof(key), "port%d", i + 1);
        const cJSON *po = cJSON_GetObjectItemCaseSensitive(root, key);
        if (json_get_int(po, "mode", DMX_MODE_DISABLED, DMX_MODE_RDM_RESPONDER, &v)) c->ports[i].mode = (dmx_mode_t)v;
    }
    /* Files from before this version are saved again: below 3 (Ghostlight,
     * Stage 1) in the slim shape; below 4 with the old 3 s source timeout,
     * which becomes the new default */
    const cJSON *version = cJSON_GetObjectItemCaseSensitive(root, "version");
    int file_version = cJSON_IsNumber(version) ? version->valueint : 0;
    bool legacy = from_file && file_version < CONFIG_FILE_VERSION;

    const cJSON *merge = cJSON_GetObjectItemCaseSensitive(root, "merge");
    if (cJSON_IsObject(merge)) {
        if (json_get_int(merge, "timeout_seconds", 1, 60, &v)) c->merge.timeout_seconds = v;
    }
    if (from_file && file_version < 4 && c->merge.timeout_seconds == 3) {
        c->merge.timeout_seconds = CONFIG_MERGE_TIMEOUT_DEFAULT;
    }

    outputs_from_json(cJSON_GetObjectItemCaseSensitive(root, "outputs"), c);

    const cJSON *node_info = cJSON_GetObjectItemCaseSensitive(root, "node_info");
    if (cJSON_IsObject(node_info)) {
        json_get_str(node_info, "short_name", c->node_info.short_name, sizeof(c->node_info.short_name));
        json_get_str(node_info, "long_name", c->node_info.long_name, sizeof(c->node_info.long_name));
        json_get_bool(node_info, "allow_ip_prog", &c->node_info.allow_ip_prog);
        if (json_get_int(node_info, "led_brightness", 0, 100, &v)) c->node_info.led_brightness = (uint8_t)v;
    }

    /* Credentials come from the config file only, never from the web API */
    const cJSON *security = cJSON_GetObjectItemCaseSensitive(root, "security");
    if (from_file && cJSON_IsObject(security)) {
        json_get_str(security, "admin_hash", c->security.admin_hash, sizeof(c->security.admin_hash));
        json_get_str(security, "admin_salt", c->security.admin_salt, sizeof(c->security.admin_salt));
        if (json_get_int(security, "admin_iterations", 0, 1000000, &v)) c->security.admin_iterations = v;
        json_get_bool(security, "no_login", &c->security.no_login);
    }

    cJSON_Delete(root);

    bool fixed = config_sanitize(c);
    memcpy(&g_config, c, sizeof(config_t));
    free(c);
    if (from_file && (legacy || fixed)) {
        ESP_LOGI(TAG, "Config upgraded/repaired, saving");
        config_save();
    }
    config_unlock();
    return ESP_OK;
}

esp_err_t config_from_json(const char *json_str)
{
    return parse_json(json_str, false);
}

const char *config_ap_password_problem(const char *pw)
{
    if (!pw) return "AP password missing";
    size_t n = strlen(pw);
    if (n == 0) return NULL;   /* no password: an open network */
    if (n < 8 || n > 63) return "AP password must be 8-63 characters (or empty for an open network)";
    if (strcmp(pw, CONFIG_DEFAULT_AP_PASSWORD) == 0) {
        return "Choose an AP password other than the factory default";
    }
    return NULL;
}

/* Output settings: refused as a whole rather than silently clamped where
 * the user would not get what they asked for */
static const char *outputs_problem(const cJSON *o)
{
    if (!o) return NULL;
    if (!cJSON_IsObject(o)) return "outputs must be an object";
    const cJSON *chs = cJSON_GetObjectItemCaseSensitive(o, "channels");
    const cJSON *x;
    config_t *cur = config_get();
    int i = 0;
    cJSON_ArrayForEach(x, chs) {
        if (i >= OUTPUT_MAX) break;
        output_channel_config_t ch = cur->outputs.engine.ch[i++];
        const cJSON *on = cJSON_GetObjectItemCaseSensitive(x, "on_level");
        const cJSON *off = cJSON_GetObjectItemCaseSensitive(x, "off_level");
        if (on && (!cJSON_IsNumber(on) || on->valuedouble < 1 || on->valuedouble > 255)) return "The on level must be 1-255";
        if (off && (!cJSON_IsNumber(off) || off->valuedouble < 0 || off->valuedouble > 254)) return "The off level must be 0-254";
        if (on) ch.on_level = (uint8_t)on->valuedouble;
        if (off) ch.off_level = (uint8_t)off->valuedouble;
        const cJSON *k = cJSON_GetObjectItemCaseSensitive(x, "kind");
        if (k && (!cJSON_IsString(k) || output_kind_from_name(k->valuestring) < 0)) return "Output kind must be \"switch\" or \"level\"";
        if (k) ch.kind = (uint8_t)output_kind_from_name(k->valuestring);
        const cJSON *l = cJSON_GetObjectItemCaseSensitive(x, "loss");
        if (l && (!cJSON_IsString(l) || output_loss_from_name(l->valuestring) < 0)) return "Loss action must be \"off\", \"stay\", \"on\" or \"value\"";
        const char *why = output_channel_problem(&ch);
        if (why) return why;
    }
    const cJSON *u = cJSON_GetObjectItemCaseSensitive(o, "universe");
    if (u) {
        if (!cJSON_IsObject(u)) return "universe must be an object";
        x = u;
        const cJSON *f = cJSON_GetObjectItemCaseSensitive(x, "from");
        if (f && (!cJSON_IsString(f) || name_index(k_from_names, OUT_FROM_LAST + 1, f->valuestring) < 0)) {
            return "Input must be \"both\", \"wired\" or \"network\"";
        }
        const cJSON *pr = cJSON_GetObjectItemCaseSensitive(x, "precedence");
        if (pr && (!cJSON_IsString(pr) || name_index(k_prec_names, OUT_PREC_LAST + 1, pr->valuestring) < 0)) {
            return "Precedence must be \"highest\", \"wired\" or \"network\"";
        }
        const cJSON *mm = cJSON_GetObjectItemCaseSensitive(x, "merge_mode");
        if (mm && (!cJSON_IsNumber(mm) || (mm->valueint != MERGE_MODE_HTP && mm->valueint != MERGE_MODE_LTP))) {
            return "Merge must be HTP (0) or LTP (1)";
        }
    }
    return NULL;
}

const char *config_update_problem(const cJSON *doc)
{
    if (!cJSON_IsObject(doc)) return "Expected a JSON object";
    const char *out_problem = outputs_problem(cJSON_GetObjectItemCaseSensitive(doc, "outputs"));
    if (out_problem) return out_problem;
    const cJSON *net = cJSON_GetObjectItemCaseSensitive(doc, "network");
    /* A new AP password must be a valid WPA2 passphrase and not the factory
     * default, or empty for an open network. */
    const cJSON *ap = cJSON_GetObjectItemCaseSensitive(net, "ap_password");
    if (ap) {
        if (!cJSON_IsString(ap)) return "AP password must be a string";
        const char *p = config_ap_password_problem(ap->valuestring);
        if (p) return p;
    }
    const cJSON *profiles = cJSON_GetObjectItemCaseSensitive(net, "wifi_profiles");
    const cJSON *prof;
    cJSON_ArrayForEach(prof, profiles) {
        const cJSON *pw = cJSON_GetObjectItemCaseSensitive(prof, "password");
        if (cJSON_IsString(pw)) {
            size_t n = strlen(pw->valuestring);
            if (n != 0 && (n < 8 || n > 64)) {
                return "WiFi password must be 8-63 characters (or 64 hex digits)";
            }
        }
    }
    for (int i = 1; i <= CONFIG_DMX_PORTS; i++) {
        char key[8];
        snprintf(key, sizeof(key), "port%d", i);
        const cJSON *m = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(doc, key), "mode");
        if (m && (!cJSON_IsNumber(m) || !board_port_mode_allowed(i, m->valueint))) {
            return "This DMX port can be off, a DMX input or an RDM responder";
        }
    }
    return NULL;
}

static cJSON *public_json(const config_t *c)
{
    cJSON *json = cJSON_CreateObject();
    if (!json) return NULL;

    cJSON *node = cJSON_AddObjectToObject(json, "node_info");
    cJSON_AddStringToObject(node, "short_name", c->node_info.short_name);
    cJSON_AddStringToObject(node, "long_name", c->node_info.long_name);
    cJSON_AddBoolToObject(node, "allow_ip_prog", c->node_info.allow_ip_prog);
    cJSON_AddNumberToObject(node, "led_brightness", c->node_info.led_brightness);

    cJSON *net = cJSON_AddObjectToObject(json, "network");
    cJSON_AddNumberToObject(net, "mode", c->network.mode);
    cJSON_AddBoolToObject(net, "ap_always", c->network.ap_always);
#if CONFIG_NODE_ETHERNET
    cJSON_AddBoolToObject(net, "eth_use_static_ip", c->network.eth_use_static_ip);
    cJSON_AddStringToObject(net, "eth_static_ip", c->network.eth_static_ip);
    cJSON_AddStringToObject(net, "eth_gateway", c->network.eth_gateway);
    cJSON_AddStringToObject(net, "eth_netmask", c->network.eth_netmask);
#endif
    cJSON_AddStringToObject(net, "ap_ssid", c->network.ap_ssid);
    cJSON_AddBoolToObject(net, "ap_open", c->network.ap_password[0] == '\0');
    cJSON_AddNumberToObject(net, "ap_channel", c->network.ap_channel);
    cJSON_AddBoolToObject(net, "ap_captive", c->network.ap_captive);
    cJSON_AddNumberToObject(net, "wifi_profile_count", c->network.wifi_profile_count);
    cJSON *profiles = cJSON_AddArrayToObject(net, "wifi_profiles");
    for (int i = 0; profiles && i < c->network.wifi_profile_count && i < CONFIG_WIFI_PROFILES_MAX; i++) {
        const config_wifi_profile_t *wp = &c->network.wifi_profiles[i];
        cJSON *p = cJSON_CreateObject();
        if (!p) break;
        cJSON_AddStringToObject(p, "ssid", wp->ssid);
        cJSON_AddNumberToObject(p, "priority", wp->priority);
        cJSON_AddBoolToObject(p, "has_password", wp->password[0] != '\0');
        cJSON_AddBoolToObject(p, "use_static_ip", wp->use_static_ip);
        cJSON_AddStringToObject(p, "static_ip", wp->static_ip);
        cJSON_AddStringToObject(p, "gateway", wp->gateway);
        cJSON_AddStringToObject(p, "netmask", wp->netmask);
        cJSON_AddItemToArray(profiles, p);
    }

    for (int p = 1; p <= CONFIG_DMX_PORTS; p++) {
        char key[8];
        snprintf(key, sizeof(key), "port%d", p);
        cJSON *po = cJSON_AddObjectToObject(json, key);
        if (po) cJSON_AddNumberToObject(po, "mode", c->ports[p - 1].mode);
    }

    cJSON *merge = cJSON_AddObjectToObject(json, "merge");
    cJSON_AddNumberToObject(merge, "timeout_seconds", c->merge.timeout_seconds);
    cJSON *outs = outputs_to_json(c);
    if (outs) cJSON_AddItemToObject(json, "outputs", outs);

    return json;
}

cJSON *config_to_public_json(const config_t *c)
{
    if (!c) return NULL;
    config_lock();
    cJSON *json = public_json(c);
    config_unlock();
    return json;
}
