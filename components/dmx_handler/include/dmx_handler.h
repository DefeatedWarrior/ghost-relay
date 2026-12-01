#ifndef DMX_HANDLER_H
#define DMX_HANDLER_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"
#include "config_manager.h"
#include "board.h"
#include "esp_dmx.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief DMX512 receive ports (built on esp_dmx)
 *
 * The number of ports and their UARTs / pins come from the board
 * (relay8-pico: port 1 on UART1, TX 25, RX 26, DIR 27).
 *
 * A port is off, a DMX input or an RDM responder: Ghost Relay never sends
 * DMX. Each running port has one input task that forwards level frames to
 * the rx callback and, as a responder, answers RDM requests (start address,
 * identify, device info).
 */

#define DMX_PORT_MAX BOARD_DMX_PORTS

#define DMX_CHANNEL_COUNT 512
#define DMX_FRAME_SIZE    (DMX_CHANNEL_COUNT + 1)   /* start code + 512 slots */

/** Input signal is considered lost after this long without a valid frame */
#define DMX_INPUT_LOSS_MS 1000

typedef struct {
    uint32_t frames_received;
    uint32_t rdm_responder_requests;  /**< RDM requests answered in responder mode */
    uint32_t error_count;             /**< framing / overflow errors on input */
    uint32_t last_frame_time_ms;
    uint16_t last_slot_count;         /**< slots in the last input frame */
    uint32_t glitches;                /**< one-frame level glitches the input
                                           filter kept out (dmx_glitch.h) */
    bool signal_present;              /**< valid DMX seen recently */
} dmx_port_stats_t;

/** Input analyser. Counters run from the port start. */
typedef struct {
    uint16_t refresh_hz;      /**< level frames (start code 0) in the last second */
    uint16_t packets_per_s;   /**< every packet in the last second */
    uint16_t slots_last;
    uint16_t slots_min;       /**< 0 = no frame yet */
    uint16_t slots_max;
    uint32_t frames;          /**< level frames */
    uint32_t err_framing;     /**< improperly framed slots (bad stop bits, noise) */
    uint32_t err_overflow;    /**< UART overflow */
    uint32_t err_short;       /**< frame cut short by a new break */
    uint32_t dropped_late;    /**< frames never forwarded: the input task was
                                   more than a frame late and a newer frame
                                   had replaced them */
    uint32_t alt_start_codes; /**< packets with a start code other than 0 / RDM */
    uint8_t last_alt_start_code;
    uint32_t rdm_packets;     /**< RDM packets seen on the line */
    uint32_t interval_min_ms; /**< shortest / longest time between level frames */
    uint32_t interval_max_ms;
} dmx_input_analysis_t;

typedef struct {
    dmx_mode_t mode;
    bool is_active;
    dmx_port_stats_t stats;
} dmx_port_status_t;

/** Input frame callback (called from the port's input task) */
typedef void (*dmx_rx_callback_t)(uint8_t port, const uint8_t *data, size_t size, void *user_data);
/** Input signal lost (called from the port's input task) */
typedef void (*dmx_loss_callback_t)(uint8_t port, void *user_data);
/** RDM identify switched on or off by a controller (responder ports) */
typedef void (*dmx_identify_callback_t)(uint8_t port, bool identify, void *user_data);

/**
 * What an RDM responder port says it is (used at the next port start).
 * Relay units: footprint = the output patch's footprint, product category
 * power control. NULL: one 512-slot "Full universe" personality, category
 * data.
 */
typedef struct {
    uint16_t footprint;            /* 1..512 */
    char description[33];          /* the personality's name */
    uint16_t product_category;     /* RDM_PRODUCT_CATEGORY_* */
    uint16_t start_address;        /* 1..(513 - footprint) */
} dmx_responder_info_t;
void dmx_handler_set_responder_info(const dmx_responder_info_t *info);
/** DMX start address of an RDM responder port (an RDM controller may have
 *  changed it); 0 if the port is not a running responder */
uint16_t dmx_handler_get_start_address(uint8_t port);
esp_err_t dmx_handler_set_start_address(uint8_t port, uint16_t address);

esp_err_t dmx_handler_init(void);
esp_err_t dmx_handler_deinit(void);

/** Stop the port if running and apply @p config (call start afterwards).
 *  Refuses DMX output and RDM controller (ESP_ERR_NOT_SUPPORTED). */
esp_err_t dmx_handler_configure_port(uint8_t port, const port_config_t *config);
esp_err_t dmx_handler_start_port(uint8_t port);
esp_err_t dmx_handler_stop_port(uint8_t port);

/** Input analyser snapshot; ESP_ERR_INVALID_STATE if the port is not running */
esp_err_t dmx_handler_get_analysis(uint8_t port, dmx_input_analysis_t *out);

esp_err_t dmx_handler_get_port_status(uint8_t port, dmx_port_status_t *status);
esp_err_t dmx_handler_register_rx_callback(uint8_t port, dmx_rx_callback_t callback,
                                           void *user_data);
esp_err_t dmx_handler_register_loss_callback(uint8_t port, dmx_loss_callback_t callback,
                                             void *user_data);
esp_err_t dmx_handler_register_identify_callback(uint8_t port,
                                                 dmx_identify_callback_t callback,
                                                 void *user_data);

#ifdef __cplusplus
}
#endif

#endif // DMX_HANDLER_H
