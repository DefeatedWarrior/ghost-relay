#ifndef CONFIG_MANAGER_H
#define CONFIG_MANAGER_H

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "board.h"
#include "board_hw.h"
#include "output_engine.h"

/** Number of DMX ports on this board (config_t.ports[]) */
#define CONFIG_DMX_PORTS BOARD_DMX_PORTS

/* DMX port modes. Ghost Relay ports only receive: disabled, DMX input, RDM
 * responder. OUTPUT and RDM_MASTER keep their numbers so old settings files
 * load (config_sanitize() turns them into the board's default mode). */
typedef enum {
    DMX_MODE_DISABLED = 0,
    DMX_MODE_OUTPUT,
    DMX_MODE_INPUT,
    DMX_MODE_RDM_MASTER,
    DMX_MODE_RDM_RESPONDER
} dmx_mode_t;

// Merge modes
typedef enum {
    MERGE_MODE_HTP = 0,
    MERGE_MODE_LTP,
    MERGE_MODE_LAST,
    MERGE_MODE_BACKUP,
    MERGE_MODE_DISABLE
} merge_mode_t;

// Protocol modes
typedef enum {
    PROTOCOL_ARTNET_ONLY = 0,
    PROTOCOL_SACN_ONLY,
    PROTOCOL_ARTNET_PRIORITY,
    PROTOCOL_SACN_PRIORITY,
    PROTOCOL_MERGE_BOTH
} protocol_mode_t;

// WiFi profile configuration storage format (different from network_manager's wifi_profile_t)
typedef struct {
    char ssid[33];          /* up to 32 bytes (802.11 limit) */
    char password[65];      /* 8-63 character passphrase or 64 hex digits */
    uint8_t priority;
    bool use_static_ip;
    char static_ip[16];
    char gateway[16];
    char netmask[16];
} config_wifi_profile_t;

/* How the node joins a network (policy in network_auto_fallback.c). In every
 * mode except AP the node's own access point comes up as a rescue when it
 * has no other connection, so it can always be reached to fix settings. */
typedef enum {
    NET_MODE_AUTO = 0,   /* Ethernet when cabled, else saved WiFi, else own AP */
    NET_MODE_ETHERNET,   /* Ethernet only */
    NET_MODE_WIFI,       /* WiFi client only (Ethernet off) */
    NET_MODE_AP,         /* standalone: own access point only */
} net_mode_t;
#define NET_MODE_LAST NET_MODE_AP

/* What the merge engine outputs once every source is lost (merge_engine.h).
 * The output channels have their own loss setting (output_engine.h). */
typedef enum {
    LOSS_HOLD_LAST_LOOK = 0,   // keep the last received levels
    LOSS_BLACKOUT,             // go to zero
    LOSS_FULL,                 // every channel at full
    LOSS_SCENE,                // given levels
    LOSS_STOP_OUTPUT,          // nothing
} loss_behavior_t;
#define LOSS_LAST LOSS_STOP_OUTPUT

/* A DMX port: wired DMX into the output universe, and the RDM responder */
typedef struct {
    dmx_mode_t mode;
} port_config_t;

#define CONFIG_ARTNET_UNIVERSE_MAX 32767
#define CONFIG_SACN_UNIVERSE_MIN   1
#define CONFIG_SACN_UNIVERSE_MAX   63999
#define CONFIG_WIFI_PROFILES_MAX   5

/* Factory AP password. It is only accepted until the first-run setup, which
 * requires a different one (or none: an empty AP password is an open
 * network). */
#define CONFIG_DEFAULT_AP_PASSWORD "12345678"

/* A source is lost after this many seconds without data. Art-Net senders
 * repeat unchanged levels only about once a second, and Wi-Fi loses a few
 * packets: 3 s (the default up to settings version 3) dropped sources that
 * were still there. */
#define CONFIG_MERGE_TIMEOUT_DEFAULT 10
/* The settings file version this firmware writes */
#define CONFIG_FILE_VERSION 4
#define CONFIG_ADMIN_USER          "admin"
#define CONFIG_ADMIN_HASH_HEX      64   /* PBKDF2-HMAC-SHA256 output, hex */
#define CONFIG_ADMIN_SALT_HEX      32   /* 16 random bytes, hex */

/*
 * The output universe: the one universe the output channels (relays,
 * analogue outputs) follow, merge slot MERGE_SLOT_OUT. Wired DMX from a DMX
 * port, Art-Net and sACN can all feed it. docs/DESIGN.md.
 */
typedef enum {
    OUT_FROM_BOTH = 0,      /* wired DMX and the network, merged */
    OUT_FROM_WIRED,         /* wired DMX only */
    OUT_FROM_NETWORK,       /* Art-Net / sACN only */
} out_from_t;
#define OUT_FROM_LAST OUT_FROM_NETWORK

/* Wired DMX against the network on one universe: the wired source's merge priority */
typedef enum {
    OUT_PREC_HIGHEST = 0,   /* merged by the universe's merge mode (priority 100, as Art-Net) */
    OUT_PREC_WIRED,         /* wired DMX wins while present (priority 201) */
    OUT_PREC_NETWORK,       /* the network wins while present (priority 1) */
} out_prec_t;
#define OUT_PREC_LAST OUT_PREC_NETWORK

typedef struct {
    uint8_t from;             /* out_from_t */
    uint8_t wired_port;       /* DMX port 1..CONFIG_DMX_PORTS (an input port), 0 = none */
    uint8_t precedence;       /* out_prec_t */
    uint8_t protocol_mode;    /* protocol_mode_t */
    uint8_t merge_mode;       /* MERGE_MODE_HTP or MERGE_MODE_LTP */
    uint16_t artnet;          /* 15-bit Port-Address */
    uint16_t sacn;            /* 1..63999 */
} out_universe_config_t;

#define CONFIG_OUTPUT_NAME_LEN 24

const char *config_out_from_name(uint8_t from);
const char *config_out_prec_name(uint8_t prec);

// Main configuration
typedef struct {
    struct {
        uint8_t mode;                 /* net_mode_t */
        bool ap_always;               /* keep own AP on next to Ethernet / WiFi */
        bool eth_use_static_ip;
        char eth_static_ip[16];
        char eth_gateway[16];
        char eth_netmask[16];
        config_wifi_profile_t wifi_profiles[CONFIG_WIFI_PROFILES_MAX];
        uint8_t wifi_profile_count;
        char ap_ssid[32];
        char ap_password[64];
        uint8_t ap_channel;
        bool ap_captive;              /* devices joining the AP get the web UI (captive portal) */
    } network;
    
    port_config_t ports[CONFIG_DMX_PORTS];   // ports[0] = port 1 ("port1" in JSON)

    /* Output channels (relays, analogue outputs): engine.count is the
     * board's channel count (board_output_count()), set by config_sanitize() */
    struct {
        output_engine_config_t engine;
        output_patch_t patch;
        char name[OUTPUT_MAX][CONFIG_OUTPUT_NAME_LEN];
        out_universe_config_t universe;
    } outputs;

    struct {
        uint8_t timeout_seconds;      // source timeout (1-60 s, default
                                      // CONFIG_MERGE_TIMEOUT_DEFAULT); sACN
                                      // sources go after 2.5 s at most
    } merge;

    struct {
        char short_name[18];
        char long_name[64];
        bool allow_ip_prog;           // consoles may change the IP address (ArtIpProg)
        uint8_t led_brightness;       // status LED, 0 (off) to 100 %
    } node_info;

    /* Web UI admin credentials. Only ever read from / written to the config
     * file: config_from_json() (the web API) cannot change them. First-run
     * setup is done once there is a hash (sign-in required) or no_login is
     * set (the owner chose to run without a password); never both. */
    struct {
        char admin_hash[CONFIG_ADMIN_HASH_HEX + 1];
        char admin_salt[CONFIG_ADMIN_SALT_HEX + 1];
        uint32_t admin_iterations;
        bool no_login;
    } security;
} config_t;

/** Called after the configuration was changed and saved */
typedef void (*config_change_callback_t)(void *user_data);

/**
 * @brief Initialize configuration manager
 * @return ESP_OK on success
 */
esp_err_t config_init(void);

/**
 * @brief Load configuration from storage
 * @return ESP_OK on success
 */
esp_err_t config_load(void);

/**
 * @brief Save configuration to storage
 * @return ESP_OK on success
 */
esp_err_t config_save(void);

/**
 * @brief Get current configuration
 * @return Pointer to config structure
 */
config_t* config_get(void);

/**
 * The settings lock. config_get() hands out the live settings, which the web
 * UI, the USB setup and Art-Net (ArtAddress, ArtIpProg) all change from their
 * own tasks: hold the lock across any read-modify-write of them, so one change
 * can't undo another made at the same moment. It is recursive, and the
 * config_* functions here take it themselves. Keep it short: don't wait for
 * other locks, the network or the DMX ports while holding it.
 * config_save() may be called with it held (the file is written without it).
 */
void config_lock(void);
void config_unlock(void);

/**
 * A copy of the settings, taken under the lock (sanitised first), for code
 * that reads many of them and then does slow work. Caller frees.
 * NULL if out of memory.
 */
config_t *config_snapshot(void);

/** How config_load() found the settings at boot */
typedef enum {
    CONFIG_LOAD_NEW = 0,        /* no settings yet (first start): factory settings */
    CONFIG_LOAD_OK,             /* config.json */
    CONFIG_LOAD_FROM_BACKUP,    /* config.json damaged or missing: the copy from before the last save */
    CONFIG_LOAD_RESET,          /* config.json damaged and no good copy: factory settings */
} config_load_result_t;

config_load_result_t config_load_result(void);

/**
 * What went wrong with the stored settings at boot, as a sentence for the
 * user (storage erased, settings restored from the backup or reset), or NULL
 * if nothing did or config_boot_notice_clear() was called.
 */
const char *config_boot_notice(void);
void config_boot_notice_clear(void);

/** Settings of DMX port @p port (1..CONFIG_DMX_PORTS), NULL if out of range */
static inline port_config_t *config_port(config_t *c, int port)
{
    return (c && port >= 1 && port <= CONFIG_DMX_PORTS) ? &c->ports[port - 1] : 0;
}

/**
 * @brief Reset to default configuration and save it. The backup copy of the
 *        old settings is deleted too.
 * @return ESP_OK on success
 */
esp_err_t config_reset_to_defaults(void);

/**
 * @brief Export config as JSON string
 * @param json_str Output JSON string (caller must free)
 * @return ESP_OK on success
 */
esp_err_t config_to_json(char **json_str);

/**
 * @brief Import config from JSON string
 * @param json_str Input JSON string
 * @return ESP_OK on success
 */
esp_err_t config_from_json(const char *json_str);

/**
 * The settings as the web API and the USB setup show them: everything except
 * the admin credentials, the AP password and Wi-Fi passwords (profiles say
 * "has_password" instead). The same shape config_from_json() takes.
 * Caller frees with cJSON_Delete().
 */
struct cJSON *config_to_public_json(const config_t *c);

/** Why @p pw can't be the AP password (8-63 characters, not the factory
 *  default; empty is fine and means an open network), or NULL if it is fine */
const char *config_ap_password_problem(const char *pw);

/**
 * Check a (partial) settings document before config_from_json(): the AP
 * password and Wi-Fi passwords it sets. Returns a message for the user, or
 * NULL if it may be applied (every other value is clamped by the parser).
 */
const char *config_update_problem(const struct cJSON *doc);

/** Parse a dotted IPv4 address into network byte order. False if it isn't one. */
bool config_parse_ipv4(const char *s, uint32_t *out);

/**
 * @brief Clamp every field of @p cfg to a valid value and make sure all
 *        strings are terminated. Returns true if anything was changed.
 */
bool config_sanitize(config_t *cfg);

/**
 * @brief True once an admin password has been set
 */
bool config_admin_password_set(void);

/**
 * @brief True once first-run setup is done: an admin password is set, or the
 *        owner chose to run without one (config_set_no_login())
 */
bool config_setup_done(void);

/**
 * @brief True if the web UI asks for the admin password
 *        (setup done and not running without a password)
 */
bool config_login_required(void);

/**
 * @brief Store a new admin password (salted PBKDF2) and save the config.
 *        @p password must be 8-63 characters. Turns sign-in on.
 */
esp_err_t config_set_admin_password(const char *password);

/**
 * @brief Run without a web UI password: forget the stored one, mark first-run
 *        setup as done, and save. Anyone who can reach the node can then
 *        change its settings.
 */
esp_err_t config_set_no_login(void);

/**
 * @brief Check @p password against the stored admin password
 *        (constant-time compare). False if no password is set.
 */
bool config_check_admin_password(const char *password);

/**
 * @brief Register the callback run by config_notify_changed() (one only)
 */
void config_register_change_callback(config_change_callback_t cb, void *user_data);

/**
 * @brief Tell the application the configuration changed so it can apply it
 *        live (call after config_from_json()/config_save()).
 */
void config_notify_changed(void);

#endif
