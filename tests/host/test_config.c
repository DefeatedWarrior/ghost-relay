/* Unit tests: components/config_manager (JSON round trip and sanitising). */
#include "config_manager.h"
#include "fakes.h"
#include "cJSON.h"
#include <stdlib.h>
#include <string.h>

static void reset(void);
#define TEST_SETUP() reset()
#include "test.h"

static config_t *cfg;

static void reset(void)
{
    host_fakes_reset();
    config_init();
    cfg = config_get();
}

static config_t defaults(void)
{
    config_t saved = *cfg, d;
    config_init();
    d = *cfg;
    *cfg = saved;
    return d;
}

/* Every field set to a valid value that differs from the default */
static void set_everything(config_t *c)
{
    c->network.mode = NET_MODE_ETHERNET;
    c->network.ap_always = true;
    c->network.eth_use_static_ip = true;
    snprintf(c->network.eth_static_ip, 16, "10.1.2.3");
    snprintf(c->network.eth_gateway, 16, "10.1.2.254");
    snprintf(c->network.eth_netmask, 16, "255.255.0.0");
    snprintf(c->network.ap_ssid, 32, "Rig \"AP\" \\ é");
    snprintf(c->network.ap_password, 64, "%s", "pass word with spaces & <tags>");
    c->network.ap_channel = 11;
    c->network.wifi_profile_count = 2;
    snprintf(c->network.wifi_profiles[0].ssid, 33, "%s", "VenueNet-0123456789abcdef-012345");   /* 32 */
    snprintf(c->network.wifi_profiles[0].password, 65, "%s",
             "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");          /* 64 */
    c->network.wifi_profiles[0].priority = 200;
    c->network.wifi_profiles[1].use_static_ip = true;
    snprintf(c->network.wifi_profiles[1].ssid, 33, "Backup");
    snprintf(c->network.wifi_profiles[1].password, 65, "backup-pass");
    snprintf(c->network.wifi_profiles[1].static_ip, 16, "192.168.50.7");
    snprintf(c->network.wifi_profiles[1].gateway, 16, "192.168.50.1");
    snprintf(c->network.wifi_profiles[1].netmask, 16, "255.255.255.0");
    for (int i = 0; i < CONFIG_DMX_PORTS; i++) {
        c->ports[i].mode = i ? DMX_MODE_INPUT : DMX_MODE_DISABLED;
    }
    out_universe_config_t *u = &c->outputs.universe;
    u->artnet = CONFIG_ARTNET_UNIVERSE_MAX;
    u->sacn = CONFIG_SACN_UNIVERSE_MAX;
    u->protocol_mode = PROTOCOL_SACN_PRIORITY;
    u->merge_mode = MERGE_MODE_LTP;
    u->from = OUT_FROM_WIRED;
    u->wired_port = 2;
    u->precedence = OUT_PREC_NETWORK;
    c->network.ap_captive = false;
    c->merge.timeout_seconds = 60;
    snprintf(c->node_info.short_name, 18, "Stage-Left-Node!!");    /* 17 */
    snprintf(c->node_info.long_name, 64, "%s",
             "A long name that fills all sixty-three bytes of the field.....");
    c->node_info.allow_ip_prog = false;
    c->node_info.led_brightness = 35;
}

/* ---- round trip --------------------------------------------------------- */

static void test_defaults_are_clean(void)
{
    config_t c = *cfg;
    CHECK(!config_sanitize(&c));
    CHECK_MEM(&c, cfg, sizeof(c));
    CHECK_EQ(cfg->ports[0].mode, DMX_MODE_RDM_RESPONDER);
    CHECK_EQ(cfg->ports[1].mode, DMX_MODE_RDM_RESPONDER);
    CHECK_EQ(cfg->outputs.universe.artnet, 0);
    CHECK_EQ(cfg->outputs.universe.sacn, 1);
    CHECK_EQ(cfg->outputs.universe.from, OUT_FROM_BOTH);
    CHECK_EQ(cfg->merge.timeout_seconds, CONFIG_MERGE_TIMEOUT_DEFAULT);
    CHECK_EQ(cfg->node_info.led_brightness, 100);
    CHECK_STR(cfg->network.ap_ssid, "GhostRelay-CDEF");
}

static void test_round_trip_every_field(void)
{
    set_everything(cfg);
    config_t want = *cfg;
    CHECK(!config_sanitize(&want));          /* the values above are all valid */
    CHECK_MEM(&want, cfg, sizeof(want));

    char *json = NULL;
    CHECK_EQ(config_to_json(&json), ESP_OK);
    CHECK(json != NULL);
    config_init();                           /* back to defaults */
    CHECK_EQ(config_from_json(json), ESP_OK);
    CHECK_MEM(cfg, &want, sizeof(want));

    /* and once more: the output is stable */
    char *json2 = NULL;
    CHECK_EQ(config_to_json(&json2), ESP_OK);
    int same = strcmp(json, json2) == 0;
    free(json);
    free(json2);
    CHECK(same);
}

static void test_round_trip_through_file(void)
{
    set_everything(cfg);
    snprintf(cfg->security.admin_hash, sizeof(cfg->security.admin_hash), "%064d", 1);
    snprintf(cfg->security.admin_salt, sizeof(cfg->security.admin_salt), "%032d", 2);
    cfg->security.admin_iterations = 4096;
    config_t want = *cfg;
    CHECK_EQ(config_save(), ESP_OK);
    CHECK(host_storage_get("config.json", NULL) != NULL);
    config_init();
    CHECK_EQ(config_load(), ESP_OK);
    CHECK_MEM(cfg, &want, sizeof(want));
    CHECK_EQ(host_storage_writes, 1);        /* a clean file is not rewritten */
}

static void test_partial_update(void)
{
    config_t before = *cfg;
    CHECK_EQ(config_from_json("{\"port2\":{\"mode\":2},\"node_info\":{\"short_name\":\"X\"}}"), ESP_OK);
    CHECK_EQ(cfg->ports[1].mode, DMX_MODE_INPUT);
    CHECK_STR(cfg->node_info.short_name, "X");
    cfg->ports[1].mode = before.ports[1].mode;
    memcpy(cfg->node_info.short_name, before.node_info.short_name, sizeof(before.node_info.short_name));
    CHECK_MEM(cfg, &before, sizeof(before));
}

static void test_bad_json_leaves_config_alone(void)
{
    config_t before = *cfg;
    static const char *bad[] = {
        "", "{", "[]", "null", "42", "\"str\"", "{\"network\":", "{\"a\":1,}", "\xff\xfe",
    };
    for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CHECK_EQ(config_from_json(bad[i]), ESP_FAIL);
    }
    CHECK_EQ(config_from_json(NULL), ESP_ERR_INVALID_ARG);
    CHECK_MEM(cfg, &before, sizeof(before));
}

static void test_wrong_types_ignored(void)
{
    config_t before = *cfg;
    CHECK_EQ(config_from_json(
        "{\"network\":[],\"port1\":\"x\",\"port2\":{\"mode\":\"2\"},\"merge\":5,"
        "\"outputs\":{\"universe\":{\"artnet\":\"7\",\"from\":3}},"
        "\"node_info\":{\"short_name\":7,\"long_name\":{}}}"), ESP_OK);
    CHECK_MEM(cfg, &before, sizeof(before));
}

static void test_from_json_clamps_numbers(void)
{
    CHECK_EQ(config_from_json(
        "{\"network\":{\"mode\":99,\"ap_channel\":0},"
        "\"port1\":{\"mode\":-3},\"port2\":{\"mode\":40},"
        "\"merge\":{\"timeout_seconds\":0},\"node_info\":{\"led_brightness\":500},"
        "\"outputs\":{\"universe\":{\"artnet\":1e9,\"sacn\":0,\"protocol_mode\":7,"
        "\"merge_mode\":-1,\"wired_port\":9}}}"), ESP_OK);
    CHECK_EQ(cfg->network.mode, NET_MODE_LAST);
    CHECK_EQ(cfg->network.ap_channel, 1);
    CHECK_EQ(cfg->ports[0].mode, DMX_MODE_DISABLED);
    CHECK_EQ(cfg->ports[1].mode, DMX_MODE_RDM_RESPONDER);
    CHECK_EQ(cfg->merge.timeout_seconds, 1);
    CHECK_EQ(cfg->node_info.led_brightness, 100);
    const out_universe_config_t *u = &cfg->outputs.universe;
    CHECK_EQ(u->artnet, CONFIG_ARTNET_UNIVERSE_MAX);
    CHECK_EQ(u->sacn, CONFIG_SACN_UNIVERSE_MIN);
    CHECK_EQ(u->protocol_mode, PROTOCOL_MERGE_BOTH);
    CHECK_EQ(u->merge_mode, MERGE_MODE_HTP);
    CHECK_EQ(u->wired_port, CONFIG_DMX_PORTS);
    config_t c = *cfg;
    CHECK(!config_sanitize(&c));
}

static void test_bool_fields_accept_numbers(void)
{
    CHECK_EQ(config_from_json("{\"network\":{\"ap_always\":1},\"node_info\":{\"allow_ip_prog\":0}}"), ESP_OK);
    CHECK(cfg->network.ap_always);
    CHECK(!cfg->node_info.allow_ip_prog);
}

static void test_long_strings_truncated(void)
{
    char json[2048];
    char longs[300];
    memset(longs, 'z', sizeof(longs) - 1);
    longs[sizeof(longs) - 1] = '\0';
    snprintf(json, sizeof(json),
             "{\"network\":{\"ap_ssid\":\"%s\",\"eth_static_ip\":\"%s\"},"
             "\"node_info\":{\"short_name\":\"%s\",\"long_name\":\"%s\"}}",
             longs, longs, longs, longs);
    CHECK_EQ(config_from_json(json), ESP_OK);
    CHECK_EQ(strlen(cfg->network.ap_ssid), sizeof(cfg->network.ap_ssid) - 1);
    CHECK_EQ(strlen(cfg->network.eth_static_ip), sizeof(cfg->network.eth_static_ip) - 1);
    CHECK_EQ(strlen(cfg->node_info.short_name), sizeof(cfg->node_info.short_name) - 1);
    CHECK_EQ(strlen(cfg->node_info.long_name), sizeof(cfg->node_info.long_name) - 1);
}

static void test_web_api_cannot_set_credentials(void)
{
    CHECK_EQ(config_from_json("{\"security\":{\"admin_hash\":\"0000000000000000000000000000000000000000000000000000000000000000\","
                              "\"admin_salt\":\"00000000000000000000000000000000\",\"admin_iterations\":4096}}"),
             ESP_OK);
    CHECK(!config_admin_password_set());
    CHECK_EQ(config_from_json("{\"security\":{\"no_login\":true}}"), ESP_OK);
    CHECK(!config_setup_done());
}

static void test_admin_password(void)
{
    CHECK(!config_check_admin_password("whatever1"));
    CHECK_EQ(config_set_admin_password("short"), ESP_ERR_INVALID_ARG);
    CHECK_EQ(config_set_admin_password("correct horse"), ESP_OK);
    CHECK(config_admin_password_set());
    CHECK(config_check_admin_password("correct horse"));
    CHECK(!config_check_admin_password("correct horsf"));
    CHECK(!config_check_admin_password(NULL));
    config_t c = *cfg;
    CHECK(!config_sanitize(&c));             /* a stored credential is valid */
}

static void test_no_login(void)
{
    CHECK(!config_setup_done());             /* factory state: first-run setup */
    CHECK(!config_login_required());
    CHECK_EQ(config_set_no_login(), ESP_OK);
    CHECK(config_setup_done());
    CHECK(!config_login_required());
    CHECK(!config_admin_password_set());

    /* survives a restart */
    config_init();
    CHECK(!config_setup_done());
    CHECK_EQ(config_load(), ESP_OK);
    CHECK(config_setup_done());
    CHECK(!config_login_required());

    /* setting a password turns sign-in back on */
    CHECK_EQ(config_set_admin_password("correct horse"), ESP_OK);
    CHECK(config_login_required());
    CHECK(!cfg->security.no_login);
    config_init();
    CHECK_EQ(config_load(), ESP_OK);
    CHECK(config_login_required());

    /* and turning it off again forgets the password */
    CHECK_EQ(config_set_no_login(), ESP_OK);
    CHECK(!config_login_required());
    CHECK(!config_check_admin_password("correct horse"));
}

/* ---- Shared checks of the web API and the USB setup -------------------- */

static void test_update_problem(void)
{
    struct { const char *json; bool ok; } cases[] = {
        { "{}", true },
        { "{\"node_info\":{\"short_name\":\"x\"}}", true },
        { "{\"network\":{\"ap_password\":\"a good one\"}}", true },
        { "{\"network\":{\"ap_password\":\"12345678\"}}", false },   /* factory default */
        { "{\"network\":{\"ap_password\":\"short\"}}", false },
        { "{\"network\":{\"ap_password\":\"\"}}", true },            /* open network */
        { "{\"network\":{\"ap_password\":5}}", false },
        { "{\"network\":{\"wifi_profiles\":[{\"ssid\":\"A\",\"password\":\"\"}]}}", true },
        { "{\"network\":{\"wifi_profiles\":[{\"ssid\":\"A\",\"password\":\"1234567\"}]}}", false },
        { "{\"network\":{\"wifi_profiles\":[{\"ssid\":\"A\",\"password\":\"12345678\"}]}}", true },
        { "{\"port1\":{\"mode\":2}}", true },                        /* DMX input */
        { "{\"port1\":{\"mode\":4}}", true },                        /* RDM responder */
        { "{\"port1\":{\"mode\":1}}", false },                       /* DMX output: never */
        { "{\"port1\":{\"mode\":3}}", false },                       /* RDM controller: never */
        { "{\"outputs\":{\"universe\":{\"merge_mode\":0}}}", true },
        { "{\"outputs\":{\"universe\":{\"merge_mode\":2}}}", false },  /* HTP or LTP only */
        { "{\"outputs\":{\"universe\":{\"from\":\"air\"}}}", false },
        { "{\"outputs\":{\"universe\":5}}", false },
        { "[1,2]", false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        cJSON *doc = cJSON_Parse(cases[i].json);
        CHECK(doc != NULL);
        const char *problem = config_update_problem(doc);
        if ((problem == NULL) != cases[i].ok) {
            printf("    %s -> %s\n", cases[i].json, problem ? problem : "accepted");
        }
        CHECK_EQ(problem == NULL, cases[i].ok);
        cJSON_Delete(doc);
    }
    CHECK(config_ap_password_problem(NULL) != NULL);
}

/* Every list full and every string at its longest still fits the file,
 * with room for a 4-port board (the host build has 2 ports) */
/* ---- local DMX (splitter / merger) -------------------------------------- */

static void test_parse_ipv4(void)
{
    uint32_t ip = 0;
    CHECK(config_parse_ipv4("10.2.70.149", &ip));
    const uint8_t *b = (const uint8_t *)&ip;
    CHECK(b[0] == 10 && b[1] == 2 && b[2] == 70 && b[3] == 149);
    CHECK(config_parse_ipv4("0.0.0.0", &ip));
    CHECK(!config_parse_ipv4("", &ip));
    CHECK(!config_parse_ipv4("10.2.70", &ip));
    CHECK(!config_parse_ipv4("10.2.70.149.1", &ip));
    CHECK(!config_parse_ipv4("10.2.70.256", &ip));
    CHECK(!config_parse_ipv4("10.2.70.1000", &ip));
    CHECK(!config_parse_ipv4("10..70.1", &ip));
    CHECK(!config_parse_ipv4(" 10.2.70.1", &ip));
    CHECK(!config_parse_ipv4("10.2.70.1 ", &ip));
    CHECK(!config_parse_ipv4("a.b.c.d", &ip));
    CHECK(!config_parse_ipv4(NULL, &ip));
}

static void test_worst_case_config_fits(void)
{
    set_everything(cfg);
    cfg->network.wifi_profile_count = CONFIG_WIFI_PROFILES_MAX;
    for (int i = 0; i < CONFIG_WIFI_PROFILES_MAX; i++) {
        config_wifi_profile_t *w = &cfg->network.wifi_profiles[i];
        memset(w->ssid, '"', 32);
        w->ssid[31] = (char)('0' + i);         /* distinct: duplicates are merged */
        w->ssid[32] = '\0';
        memset(w->password, '\\', 64);
        w->password[64] = '\0';
        w->use_static_ip = true;
        snprintf(w->static_ip, 16, "192.168.100.200");
        snprintf(w->gateway, 16, "192.168.100.254");
        snprintf(w->netmask, 16, "255.255.255.255");
        w->priority = 255;
    }
    memset(cfg->network.ap_ssid, '"', 31);
    cfg->network.ap_ssid[31] = '\0';
    memset(cfg->network.ap_password, '\\', 63);
    cfg->network.ap_password[63] = '\0';
    snprintf(cfg->security.admin_hash, sizeof(cfg->security.admin_hash), "%064d", 1);
    snprintf(cfg->security.admin_salt, sizeof(cfg->security.admin_salt), "%032d", 2);
    cfg->security.admin_iterations = 100000;
    CHECK(!config_sanitize(cfg));

    char *json = NULL;
    CHECK_EQ(config_to_json(&json), ESP_OK);
    size_t len = strlen(json);
    free(json);
    printf("    worst case: %zu bytes (limit %d)\n", len, 8192);
    CHECK(len < 8192 - 256);

    config_t want = *cfg;
    CHECK_EQ(config_save(), ESP_OK);
    config_init();
    CHECK_EQ(config_load(), ESP_OK);
    CHECK_MEM(cfg, &want, sizeof(want));
}

static void test_public_json_has_no_secrets(void)
{
    CHECK_EQ(config_set_admin_password("correct horse"), ESP_OK);
    CHECK_EQ(config_from_json("{\"network\":{\"ap_password\":\"ap secret 1\","
                              "\"wifi_profiles\":[{\"ssid\":\"Venue\",\"password\":\"wifi secret\"}]}}"),
             ESP_OK);
    cJSON *pub = config_to_public_json(cfg);
    CHECK(pub != NULL);
    char *s = cJSON_PrintUnformatted(pub);
    CHECK(s != NULL);
    CHECK(strstr(s, "ap secret 1") == NULL);
    CHECK(strstr(s, "wifi secret") == NULL);
    CHECK(strstr(s, "security") == NULL);
    CHECK(strstr(s, "admin_hash") == NULL);
    CHECK(strstr(s, "\"has_password\":true") != NULL);
    CHECK(strstr(s, "\"ap_open\":false") != NULL);
    /* It is the shape config_from_json() takes: feeding it back changes nothing */
    config_t before = *cfg;
    CHECK_EQ(config_from_json(s), ESP_OK);
    CHECK_MEM(&before, cfg, sizeof(before));
    cJSON_free(s);
    cJSON_Delete(pub);
}

/* ---- WiFi profiles ------------------------------------------------------- */

static void test_wifi_profiles(void)
{
    CHECK_EQ(config_from_json(
        "{\"network\":{\"wifi_profiles\":["
        "{\"ssid\":\"A\",\"password\":\"pa\"},"
        "{\"ssid\":\"\"},"                       /* empty: skipped */
        "{\"password\":\"x\"},"                  /* no SSID: skipped */
        "7,"                                     /* not an object */
        "{\"ssid\":\"A\",\"password\":\"dup\"},"  /* duplicate: skipped */
        "{\"ssid\":\"B\",\"password\":\"pb\",\"priority\":999,\"use_static_ip\":true},"
        "{\"ssid\":\"C\"},{\"ssid\":\"D\"},{\"ssid\":\"E\"},{\"ssid\":\"F\"}"   /* F: over the limit */
        "]}}"), ESP_OK);
    CHECK_EQ(cfg->network.wifi_profile_count, CONFIG_WIFI_PROFILES_MAX);
    CHECK_STR(cfg->network.wifi_profiles[0].ssid, "A");
    CHECK_STR(cfg->network.wifi_profiles[0].password, "pa");
    CHECK_STR(cfg->network.wifi_profiles[1].ssid, "B");
    CHECK_EQ(cfg->network.wifi_profiles[1].priority, 255);
    CHECK(cfg->network.wifi_profiles[1].use_static_ip);
    CHECK_STR(cfg->network.wifi_profiles[4].ssid, "E");

    /* The web UI sends profiles without passwords: the stored one is kept */
    CHECK_EQ(config_from_json("{\"network\":{\"wifi_profiles\":[{\"ssid\":\"B\"},{\"ssid\":\"New\"}]}}"), ESP_OK);
    CHECK_EQ(cfg->network.wifi_profile_count, 2);
    CHECK_STR(cfg->network.wifi_profiles[0].password, "pb");
    CHECK_STR(cfg->network.wifi_profiles[1].password, "");
    CHECK_STR(cfg->network.wifi_profiles[2].ssid, "");

    CHECK_EQ(config_from_json("{\"network\":{\"wifi_profiles\":[]}}"), ESP_OK);
    CHECK_EQ(cfg->network.wifi_profile_count, 0);
}

/* ---- loading from storage ------------------------------------------------- */

static void test_load_missing_file_saves_defaults(void)
{
    CHECK_EQ(config_load(), ESP_OK);
    CHECK_EQ(host_storage_writes, 1);
    CHECK(host_storage_get("config.json", NULL) != NULL);
}

static void test_load_corrupt_file_uses_defaults(void)
{
    config_t want = defaults();
    cfg->ports[0].mode = DMX_MODE_INPUT;
    host_storage_put("config.json", "{\"port1\":", 9);
    CHECK_EQ(config_load(), ESP_OK);
    CHECK_MEM(cfg, &want, sizeof(want));
    CHECK_EQ(host_storage_writes, 1);       /* replaced by a good file */
}

static void test_save_keeps_previous_copy(void)
{
    cfg->merge.timeout_seconds = 9;
    CHECK_EQ(config_save(), ESP_OK);
    CHECK(host_storage_get("config.bak", NULL) == NULL);   /* nothing to keep yet */
    cfg->merge.timeout_seconds = 7;
    CHECK_EQ(config_save(), ESP_OK);
    size_t n = 0;
    const char *bak = host_storage_get("config.bak", &n);
    CHECK(bak != NULL);
    char *copy = strndup(bak, n);
    CHECK(strstr(copy, "\"timeout_seconds\":9") != NULL);
    free(copy);
}

static void test_load_damaged_file_uses_backup(void)
{
    cfg->merge.timeout_seconds = 9;
    CHECK_EQ(config_save(), ESP_OK);
    cfg->merge.timeout_seconds = 7;
    CHECK_EQ(config_save(), ESP_OK);
    host_storage_put("config.json", "{\"merge\":", 9);   /* damaged after the save */
    config_init();
    CHECK_EQ(config_load(), ESP_OK);
    CHECK_EQ(cfg->merge.timeout_seconds, 9);
    CHECK_EQ(config_load_result(), CONFIG_LOAD_FROM_BACKUP);
    CHECK(config_boot_notice() != NULL);
    size_t n = 0;
    const char *bad = host_storage_get("config.bad", &n);
    CHECK(bad != NULL && n == 9);                 /* kept for a look, not as the backup */
    CHECK(host_storage_get("config.json", NULL) != NULL);
    const char *bak = host_storage_get("config.bak", &n);
    CHECK(bak != NULL);
    char *copy = strndup(bak, n);
    CHECK(strstr(copy, "\"timeout_seconds\":9") != NULL);
    free(copy);
}

static void test_load_power_cut_between_renames(void)
{
    /* Saved settings only as config.bak: the save stopped after moving the
     * old file aside */
    cfg->merge.timeout_seconds = 9;
    CHECK_EQ(config_save(), ESP_OK);
    size_t n = 0;
    char *saved = strndup(host_storage_get("config.json", &n), n);
    host_fakes_reset();
    host_storage_put("config.bak", saved, strlen(saved));
    free(saved);
    config_init();
    CHECK_EQ(config_load(), ESP_OK);
    CHECK_EQ(cfg->merge.timeout_seconds, 9);
    CHECK_EQ(config_load_result(), CONFIG_LOAD_FROM_BACKUP);
}

static void test_load_damaged_without_backup(void)
{
    host_storage_put("config.json", "garbage", 7);
    host_storage_put("config.bak", "{", 1);
    CHECK_EQ(config_load(), ESP_OK);
    config_t want = defaults();
    CHECK_MEM(cfg, &want, sizeof(want));
    CHECK_EQ(config_load_result(), CONFIG_LOAD_RESET);
    CHECK(config_boot_notice() != NULL);
    CHECK(host_storage_get("config.bad", NULL) != NULL);
}

static void test_load_first_start_is_quiet(void)
{
    CHECK_EQ(config_load(), ESP_OK);
    CHECK_EQ(config_load_result(), CONFIG_LOAD_NEW);
    CHECK(config_boot_notice() == NULL);
    CHECK_EQ(config_load(), ESP_OK);
    CHECK_EQ(config_load_result(), CONFIG_LOAD_OK);
    CHECK(config_boot_notice() == NULL);
}

static void test_reset_deletes_old_copies(void)
{
    CHECK_EQ(config_save(), ESP_OK);
    CHECK_EQ(config_save(), ESP_OK);
    host_storage_put("config.bad", "x", 1);
    CHECK(host_storage_get("config.bak", NULL) != NULL);
    CHECK_EQ(config_reset_to_defaults(), ESP_OK);
    CHECK(host_storage_get("config.json", NULL) != NULL);
    CHECK(host_storage_get("config.bak", NULL) == NULL);
    CHECK(host_storage_get("config.bad", NULL) == NULL);
}

/* Runs last: the notice stays cleared */
static void test_boot_notice(void)
{
    CHECK_EQ(config_load(), ESP_OK);          /* first start */
    CHECK(config_boot_notice() == NULL);
    host_storage_formatted = true;            /* storage was erased at boot */
    CHECK(config_boot_notice() != NULL);
    config_boot_notice_clear();
    CHECK(config_boot_notice() == NULL);
}

static void test_snapshot(void)
{
    cfg->merge.timeout_seconds = 9;
    config_t *c = config_snapshot();
    CHECK(c != NULL);
    CHECK_MEM(c, cfg, sizeof(*c));
    cfg->merge.timeout_seconds = 7;
    CHECK_EQ(c->merge.timeout_seconds, 9);    /* a copy */
    free(c);
}

static void test_load_oversized_file(void)
{
    /* More than the 8 KiB the loader reads: the JSON is cut and rejected */
    size_t n = 9000;
    char *big = malloc(n);
    memset(big, ' ', n);
    const char *head = "{\"merge\":{\"timeout_seconds\":9}";
    memcpy(big, head, strlen(head));
    big[n - 1] = '}';
    host_storage_put("config.json", big, n);
    free(big);
    CHECK_EQ(config_load(), ESP_OK);
    CHECK_EQ(cfg->merge.timeout_seconds, CONFIG_MERGE_TIMEOUT_DEFAULT);
}

static void test_load_legacy_file(void)
{
    /* A Ghostlight / Stage 1 file: no "version" (or below 3), per-port
     * universes, a DMX output port, send_to: read and saved again slim */
    const char *legacy = "{\"port1\":{\"mode\":1,\"universe_primary\":5,\"send_to\":\"all\"},"
                         "\"port2\":{\"mode\":2,\"rules\":[]},"
                         "\"tester\":{\"ports\":[{\"role\":\"send\"}]},"
                         "\"merge\":{\"timeout_seconds\":7,\"loss_behavior\":2},"
                         "\"node_info\":{\"sacn_priority\":150},"
                         "\"network\":{\"use_ethernet\":false}}";
    host_storage_put("config.json", legacy, strlen(legacy));
    CHECK_EQ(config_load(), ESP_OK);
    CHECK_EQ(cfg->ports[0].mode, DMX_MODE_RDM_RESPONDER);   /* output: the board's default */
    CHECK_EQ(cfg->ports[1].mode, DMX_MODE_INPUT);
    CHECK_EQ(cfg->merge.timeout_seconds, 7);
    CHECK_EQ(cfg->network.mode, NET_MODE_WIFI);
    CHECK_EQ(host_storage_writes, 1);           /* upgraded file written back */
    size_t len = 0;
    const char *file = host_storage_get("config.json", &len);
    CHECK(file != NULL);
    char saved[8192] = {0};
    memcpy(saved, file, len < sizeof(saved) - 1 ? len : sizeof(saved) - 1);   /* not terminated */
    CHECK(strstr(saved, "\"version\":4") != NULL);
    CHECK(strstr(saved, "send_to") == NULL);
    CHECK(strstr(saved, "tester") == NULL);
    CHECK(strstr(saved, "universe_primary") == NULL);

    /* a version 4 file that needs nothing is not written again */
    host_storage_writes = 0;
    config_init();
    CHECK_EQ(config_load(), ESP_OK);
    CHECK_EQ(host_storage_writes, 0);
}

static void test_load_version3_timeout(void)
{
    /* Version 3 kept the old 3 s default: it becomes 10 s and the file is
     * saved again. A timeout someone chose stays. */
    const char *v3 = "{\"version\":3,\"merge\":{\"timeout_seconds\":3}}";
    host_storage_put("config.json", v3, strlen(v3));
    host_storage_writes = 0;
    CHECK_EQ(config_load(), ESP_OK);
    CHECK_EQ(cfg->merge.timeout_seconds, CONFIG_MERGE_TIMEOUT_DEFAULT);
    CHECK_EQ(host_storage_writes, 1);

    config_init();
    const char *chosen = "{\"version\":3,\"merge\":{\"timeout_seconds\":5}}";
    host_storage_put("config.json", chosen, strlen(chosen));
    CHECK_EQ(config_load(), ESP_OK);
    CHECK_EQ(cfg->merge.timeout_seconds, 5);

    /* version 4: 3 s is a choice now */
    config_init();
    const char *v4 = "{\"version\":4,\"merge\":{\"timeout_seconds\":3}}";
    host_storage_put("config.json", v4, strlen(v4));
    host_storage_writes = 0;
    CHECK_EQ(config_load(), ESP_OK);
    CHECK_EQ(cfg->merge.timeout_seconds, 3);
    CHECK_EQ(host_storage_writes, 0);
}

static void test_load_bad_credentials_dropped(void)
{
    const char *f = "{\"version\":2,\"security\":{\"admin_hash\":\"nothex\",\"admin_salt\":\"00\","
                    "\"admin_iterations\":4096}}";
    host_storage_put("config.json", f, strlen(f));
    CHECK_EQ(config_load(), ESP_OK);
    CHECK(!config_admin_password_set());
}

/* ---- config_sanitize ------------------------------------------------------ */

static void test_sanitize_clamps_every_field(void)
{
    config_t c = *cfg, d = defaults();
    c.network.mode = 200;
    c.network.ap_channel = 14;
    for (int i = 0; i < CONFIG_DMX_PORTS; i++) c.ports[i].mode = (dmx_mode_t)9;
    c.merge.timeout_seconds = 61;
    c.node_info.led_brightness = 101;
    out_universe_config_t *u = &c.outputs.universe;
    u->from = OUT_FROM_LAST + 1;
    u->precedence = OUT_PREC_LAST + 1;
    u->protocol_mode = PROTOCOL_MERGE_BOTH + 1;
    u->merge_mode = MERGE_MODE_LAST;           /* HTP or LTP only */
    u->artnet = CONFIG_ARTNET_UNIVERSE_MAX + 1;
    u->sacn = CONFIG_SACN_UNIVERSE_MAX + 1;
    CHECK(config_sanitize(&c));
    CHECK_MEM(&c, &d, sizeof(c));            /* every field back to its default */

    /* the other end of each range, and modes that send */
    c.network.ap_channel = 0;
    c.merge.timeout_seconds = 0;
    c.outputs.universe.sacn = 0;
    c.ports[0].mode = DMX_MODE_OUTPUT;
    c.ports[1].mode = DMX_MODE_RDM_MASTER;
    CHECK(config_sanitize(&c));
    CHECK_MEM(&c, &d, sizeof(c));
}

static void test_sanitize_keeps_range_edges(void)
{
    config_t c = *cfg;
    c.network.mode = NET_MODE_LAST;
    c.network.ap_channel = 13;
    c.ports[0].mode = DMX_MODE_DISABLED;
    c.ports[1].mode = DMX_MODE_INPUT;
    out_universe_config_t *u = &c.outputs.universe;
    u->artnet = CONFIG_ARTNET_UNIVERSE_MAX;
    u->sacn = CONFIG_SACN_UNIVERSE_MAX;
    u->protocol_mode = PROTOCOL_ARTNET_ONLY;
    u->merge_mode = MERGE_MODE_LTP;
    u->from = OUT_FROM_LAST;
    u->precedence = OUT_PREC_LAST;
    u->wired_port = CONFIG_DMX_PORTS;
    c.merge.timeout_seconds = 1;
    c.node_info.led_brightness = 0;           /* LED off */
    config_t before = c;
    CHECK(!config_sanitize(&c));
    CHECK_MEM(&c, &before, sizeof(c));
    c.merge.timeout_seconds = 60;
    u->sacn = CONFIG_SACN_UNIVERSE_MIN;
    u->artnet = 0;
    before = c;
    CHECK(!config_sanitize(&c));
    CHECK_MEM(&c, &before, sizeof(c));
}

static void test_sanitize_terminates_strings(void)
{
    config_t c = *cfg;
    memset(c.network.eth_static_ip, 'a', sizeof(c.network.eth_static_ip));
    memset(c.network.eth_gateway, 'b', sizeof(c.network.eth_gateway));
    memset(c.network.eth_netmask, 'c', sizeof(c.network.eth_netmask));
    memset(c.network.ap_ssid, 'd', sizeof(c.network.ap_ssid));
    memset(c.network.ap_password, 'e', sizeof(c.network.ap_password));
    memset(c.node_info.short_name, 'f', sizeof(c.node_info.short_name));
    memset(c.node_info.long_name, 'g', sizeof(c.node_info.long_name));
    for (int i = 0; i < CONFIG_WIFI_PROFILES_MAX; i++) {
        config_wifi_profile_t *w = &c.network.wifi_profiles[i];
        memset(w->ssid, 'h', sizeof(w->ssid));
        memset(w->password, 'h', sizeof(w->password));
        memset(w->static_ip, 'h', sizeof(w->static_ip));
        memset(w->gateway, 'h', sizeof(w->gateway));
        memset(w->netmask, 'h', sizeof(w->netmask));
    }
    c.network.wifi_profile_count = 1;
    memset(c.security.admin_hash, 'i', sizeof(c.security.admin_hash));
    memset(c.security.admin_salt, 'j', sizeof(c.security.admin_salt));
    config_sanitize(&c);
    CHECK_EQ(strlen(c.network.eth_static_ip), sizeof(c.network.eth_static_ip) - 1);
    CHECK_EQ(strlen(c.network.eth_gateway), sizeof(c.network.eth_gateway) - 1);
    CHECK_EQ(strlen(c.network.eth_netmask), sizeof(c.network.eth_netmask) - 1);
    CHECK_EQ(strlen(c.network.ap_ssid), sizeof(c.network.ap_ssid) - 1);
    CHECK_EQ(strlen(c.network.ap_password), sizeof(c.network.ap_password) - 1);
    CHECK_EQ(strlen(c.node_info.short_name), sizeof(c.node_info.short_name) - 1);
    CHECK_EQ(strlen(c.node_info.long_name), sizeof(c.node_info.long_name) - 1);
    for (int i = 0; i < CONFIG_WIFI_PROFILES_MAX; i++) {
        config_wifi_profile_t *w = &c.network.wifi_profiles[i];
        CHECK_EQ(strnlen(w->ssid, sizeof(w->ssid)), sizeof(w->ssid) - 1);
        CHECK_EQ(strnlen(w->password, sizeof(w->password)), sizeof(w->password) - 1);
        CHECK_EQ(strnlen(w->static_ip, sizeof(w->static_ip)), sizeof(w->static_ip) - 1);
        CHECK_EQ(strnlen(w->gateway, sizeof(w->gateway)), sizeof(w->gateway) - 1);
        CHECK_EQ(strnlen(w->netmask, sizeof(w->netmask)), sizeof(w->netmask) - 1);
    }
    CHECK_EQ(c.security.admin_hash[0], '\0');   /* not hex: credential dropped */
    CHECK(!config_sanitize(&c));
}

static void test_sanitize_wifi_profiles(void)
{
    config_t c = *cfg;
    c.network.wifi_profile_count = 200;
    for (int i = 0; i < CONFIG_WIFI_PROFILES_MAX; i++) {
        snprintf(c.network.wifi_profiles[i].ssid, 33, "%s", (i % 2) ? "" : "net");
        c.network.wifi_profiles[i].priority = (uint8_t)i;
    }
    CHECK(config_sanitize(&c));
    CHECK_EQ(c.network.wifi_profile_count, 3);   /* the empty SSIDs are dropped */
    CHECK_EQ(c.network.wifi_profiles[0].priority, 0);
    CHECK_EQ(c.network.wifi_profiles[1].priority, 2);
    CHECK_EQ(c.network.wifi_profiles[2].priority, 4);
}

static void test_sanitize_names_and_passwords(void)
{
    config_t c = *cfg;
    c.network.ap_ssid[0] = '\0';
    c.node_info.short_name[0] = '\0';
    snprintf(c.network.ap_password, 64, "1234567");   /* shorter than WPA2 allows */
    CHECK(config_sanitize(&c));
    CHECK_STR(c.network.ap_ssid, "GhostRelay-CDEF");
    CHECK_STR(c.node_info.short_name, "GhostRelay-CDEF");
    CHECK_STR(c.network.ap_password, CONFIG_DEFAULT_AP_PASSWORD);
    c.network.ap_password[0] = '\0';                  /* open AP is allowed */
    CHECK(!config_sanitize(&c));
}

static void test_sanitize_credentials(void)
{
    config_t c = *cfg;
    snprintf(c.security.admin_hash, sizeof(c.security.admin_hash), "%064d", 0);
    snprintf(c.security.admin_salt, sizeof(c.security.admin_salt), "%032d", 0);
    c.security.admin_iterations = 1000;
    CHECK(!config_sanitize(&c));
    c.security.admin_iterations = 999;
    CHECK(config_sanitize(&c));
    CHECK_EQ(c.security.admin_hash[0], '\0');
    snprintf(c.security.admin_hash, sizeof(c.security.admin_hash), "%064d", 0);
    snprintf(c.security.admin_salt, sizeof(c.security.admin_salt), "%031d", 0);   /* short salt */
    c.security.admin_iterations = 4096;
    CHECK(config_sanitize(&c));
    CHECK_EQ(c.security.admin_hash[0], '\0');
    /* a stored password and "no password" at once: the password wins */
    snprintf(c.security.admin_salt, sizeof(c.security.admin_salt), "%032d", 0);
    snprintf(c.security.admin_hash, sizeof(c.security.admin_hash), "%064d", 0);
    c.security.admin_iterations = 4096;
    c.security.no_login = true;
    CHECK(config_sanitize(&c));
    CHECK(!c.security.no_login);
    CHECK(c.security.admin_hash[0] != '\0');
}

int main(void)
{
    RUN(test_defaults_are_clean);
    RUN(test_round_trip_every_field);
    RUN(test_round_trip_through_file);
    RUN(test_partial_update);
    RUN(test_bad_json_leaves_config_alone);
    RUN(test_wrong_types_ignored);
    RUN(test_from_json_clamps_numbers);
    RUN(test_bool_fields_accept_numbers);
    RUN(test_long_strings_truncated);
    RUN(test_web_api_cannot_set_credentials);
    RUN(test_admin_password);
    RUN(test_no_login);
    RUN(test_wifi_profiles);
    RUN(test_load_missing_file_saves_defaults);
    RUN(test_load_corrupt_file_uses_defaults);
    RUN(test_save_keeps_previous_copy);
    RUN(test_load_damaged_file_uses_backup);
    RUN(test_load_power_cut_between_renames);
    RUN(test_load_damaged_without_backup);
    RUN(test_load_first_start_is_quiet);
    RUN(test_reset_deletes_old_copies);
    RUN(test_snapshot);
    RUN(test_load_oversized_file);
    RUN(test_load_legacy_file);
    RUN(test_load_version3_timeout);
    RUN(test_load_bad_credentials_dropped);
    RUN(test_sanitize_clamps_every_field);
    RUN(test_sanitize_keeps_range_edges);
    RUN(test_sanitize_terminates_strings);
    RUN(test_sanitize_wifi_profiles);
    RUN(test_sanitize_names_and_passwords);
    RUN(test_sanitize_credentials);
    RUN(test_update_problem);
    RUN(test_parse_ipv4);
    RUN(test_worst_case_config_fits);
    RUN(test_public_json_has_no_secrets);
    RUN(test_boot_notice);
    return test_summary();
}
