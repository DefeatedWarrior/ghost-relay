/* Settings on relay8-pico (built with stubs_relay8/sdkconfig.h: 1 DMX port,
 * 8 relays): defaults, the passive-thru port's modes, output settings and
 * their JSON. */
#include "config_manager.h"
#include "fakes.h"
#include "cJSON.h"
#include <stdlib.h>
#include <string.h>

static void reset(void);
#define TEST_SETUP() reset()
#include "test.h"

static config_t *cfg;

/* config_update_problem() on a JSON text: true if the update is refused.
 * Frees the parsed document (LeakSanitizer on the Linux CI). */
static bool refused(const char *json)
{
    cJSON *doc = cJSON_Parse(json);
    bool bad = config_update_problem(doc) != NULL;
    cJSON_Delete(doc);
    return bad;
}

static void reset(void)
{
    host_fakes_reset();
    config_init();
    cfg = config_get();
}

static void test_defaults(void)
{
    CHECK_EQ(CONFIG_DMX_PORTS, 1);
    CHECK_EQ(cfg->ports[0].mode, DMX_MODE_RDM_RESPONDER);
    CHECK_EQ(cfg->outputs.engine.count, 8);
    for (int i = 0; i < 8; i++) {
        CHECK_EQ(cfg->outputs.engine.ch[i].kind, OUTPUT_KIND_SWITCH);
        CHECK_EQ(cfg->outputs.engine.ch[i].on_level, 128);
        CHECK_EQ(cfg->outputs.engine.ch[i].off_level, 118);
        CHECK_EQ(cfg->outputs.engine.ch[i].min_ms, 100);
        CHECK_EQ(cfg->outputs.engine.ch[i].loss, OUTPUT_LOSS_OFF);
    }
    CHECK_EQ(cfg->outputs.patch.mode, OUTPUT_PATCH_CONSECUTIVE);
    CHECK_EQ(cfg->outputs.patch.start, 1);
    const out_universe_config_t *u = &cfg->outputs.universe;
    CHECK_EQ(u->artnet, 0);
    CHECK_EQ(u->sacn, 1);
    CHECK_EQ(u->from, OUT_FROM_BOTH);
    CHECK_EQ(u->wired_port, 1);
    CHECK_EQ(u->precedence, OUT_PREC_HIGHEST);
    CHECK(!config_sanitize(cfg));
}

static void test_port_never_transmits(void)
{
    CHECK(refused("{\"port1\":{\"mode\":1}}"));   /* web API: refused */
    CHECK_EQ(config_from_json("{\"port1\":{\"mode\":2}}"), ESP_OK);
    CHECK_EQ(cfg->ports[0].mode, DMX_MODE_INPUT);
    /* a sending mode becomes the board's default, the RDM responder */
    CHECK_EQ(config_from_json("{\"port1\":{\"mode\":1}}"), ESP_OK);      /* output */
    CHECK_EQ(cfg->ports[0].mode, DMX_MODE_RDM_RESPONDER);
    CHECK_EQ(config_from_json("{\"port1\":{\"mode\":3}}"), ESP_OK);      /* RDM controller */
    CHECK_EQ(cfg->ports[0].mode, DMX_MODE_RDM_RESPONDER);
    CHECK_EQ(config_from_json("{\"port1\":{\"mode\":0}}"), ESP_OK);
    CHECK_EQ(cfg->ports[0].mode, DMX_MODE_DISABLED);
    /* a stored file saying "output" is repaired too */
    cfg->ports[0].mode = DMX_MODE_OUTPUT;
    CHECK(config_sanitize(cfg));
    CHECK_EQ(cfg->ports[0].mode, DMX_MODE_RDM_RESPONDER);
}

static void test_outputs_json_round_trip(void)
{
    const char *doc = "{\"outputs\":{\"surge_ms\":250,"
        "\"patch\":{\"mode\":\"custom\",\"start\":100,\"custom\":[10,20]},"
        "\"channels\":[{\"name\":\"Smoke\",\"on_level\":200,\"off_level\":50,\"min_ms\":1000,\"loss\":\"stay\"},"
        "{\"loss\":\"on\"}],"
        "\"universe\":{\"artnet\":17,\"sacn\":42,\"from\":\"wired\",\"precedence\":\"network\",\"merge_mode\":1}}}";
    CHECK(!refused(doc));
    CHECK_EQ(config_from_json(doc), ESP_OK);
    CHECK_EQ(cfg->outputs.engine.surge_ms, 250);
    CHECK_EQ(cfg->outputs.patch.mode, OUTPUT_PATCH_CUSTOM);
    CHECK_EQ(cfg->outputs.patch.custom[0], 10);
    CHECK_EQ(cfg->outputs.patch.custom[1], 20);
    CHECK_STR(cfg->outputs.name[0], "Smoke");
    CHECK_EQ(cfg->outputs.engine.ch[0].on_level, 200);
    CHECK_EQ(cfg->outputs.engine.ch[0].min_ms, 1000);
    CHECK_EQ(cfg->outputs.engine.ch[0].loss, OUTPUT_LOSS_STAY);
    CHECK_EQ(cfg->outputs.engine.ch[1].loss, OUTPUT_LOSS_ON);
    CHECK_EQ(cfg->outputs.engine.ch[1].on_level, 128);       /* not named: unchanged */
    CHECK_EQ(cfg->outputs.universe.from, OUT_FROM_WIRED);
    CHECK_EQ(cfg->outputs.universe.precedence, OUT_PREC_NETWORK);
    CHECK_EQ(cfg->outputs.universe.artnet, 17);
    CHECK_EQ(cfg->outputs.universe.sacn, 42);
    CHECK_EQ(cfg->outputs.universe.merge_mode, MERGE_MODE_LTP);

    char *json = NULL;
    CHECK_EQ(config_to_json(&json), ESP_OK);
    config_t before = *cfg;
    config_init();                       /* defaults */
    CHECK_EQ(config_from_json(json), ESP_OK);
    free(json);
    CHECK_MEM(&cfg->outputs, &before.outputs, sizeof(before.outputs));
}

/* A Stage 1 file: four "universes", a universe per custom entry */
static void test_outputs_stage1_file(void)
{
    const char *doc = "{\"outputs\":{"
        "\"patch\":{\"mode\":\"custom\",\"universe\":2,\"start\":100,"
        "\"custom\":[{\"universe\":1,\"address\":10},{\"universe\":2,\"address\":20}]},"
        "\"universes\":[{\"from\":\"wired\"},"
        "{\"enabled\":true,\"artnet\":17,\"sacn\":42,\"from\":\"network\",\"merge_mode\":1}]}}";
    CHECK_EQ(config_from_json(doc), ESP_OK);
    CHECK_EQ(cfg->outputs.patch.custom[0], 0);               /* on another universe: not patched */
    CHECK_EQ(cfg->outputs.patch.custom[1], 20);
    CHECK_EQ(cfg->outputs.universe.artnet, 17);              /* the patch's universe */
    CHECK_EQ(cfg->outputs.universe.sacn, 42);
    CHECK_EQ(cfg->outputs.universe.from, OUT_FROM_NETWORK);
    CHECK_EQ(cfg->outputs.universe.merge_mode, MERGE_MODE_LTP);
}

static void test_outputs_refused(void)
{
    CHECK(refused("{\"outputs\":{\"channels\":[{\"on_level\":100,\"off_level\":100}]}}"));
    CHECK(refused("{\"outputs\":{\"channels\":[{\"off_level\":200}]}}"));  /* above on 128 */
    CHECK(refused("{\"outputs\":{\"channels\":[{\"loss\":\"explode\"}]}}"));
    CHECK(refused("{\"outputs\":{\"universe\":{\"from\":\"air\"}}}"));
    CHECK(refused("{\"outputs\":{\"universe\":{\"precedence\":\"loudest\"}}}"));
    CHECK(refused("{\"outputs\":{\"universe\":{\"merge_mode\":3}}}"));
}

static void test_outputs_clamped(void)
{
    CHECK_EQ(config_from_json("{\"outputs\":{\"patch\":{\"start\":512}}}"), ESP_OK);
    CHECK_EQ(cfg->outputs.patch.start, 505);                 /* 8 relays must fit */
    cfg->outputs.engine.count = 3;                           /* the board decides */
    cfg->outputs.universe.wired_port = 2;                 /* no port 2 */
    CHECK(config_sanitize(cfg));
    CHECK_EQ(cfg->outputs.engine.count, 8);
    CHECK_EQ(cfg->outputs.universe.wired_port, 0);
    cfg->outputs.universe.from = OUT_FROM_WIRED;          /* wired with no port */
    CHECK(config_sanitize(cfg));
    CHECK_EQ(cfg->outputs.universe.from, OUT_FROM_BOTH);
}

static void test_public_json_has_outputs(void)
{
    cJSON *j = config_to_public_json(cfg);
    const cJSON *o = cJSON_GetObjectItemCaseSensitive(j, "outputs");
    CHECK(cJSON_IsObject(o));
    CHECK_EQ(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(o, "channels")), 8);
    CHECK(cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(o, "universe")));
    cJSON_Delete(j);
}

int main(void)
{
    RUN(test_defaults);
    RUN(test_port_never_transmits);
    RUN(test_outputs_json_round_trip);
    RUN(test_outputs_stage1_file);
    RUN(test_outputs_refused);
    RUN(test_outputs_clamped);
    RUN(test_public_json_has_outputs);
    return test_summary();
}
