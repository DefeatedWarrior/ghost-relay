/* Host test build: the sdkconfig options the tested components read.
 * relay8-pico variant (1 DMX port, 8 relays, no Ethernet), every feature on. */
#pragma once
#define CONFIG_IDF_TARGET_ESP32 1
#define CONFIG_FREERTOS_HZ 1000
#define CONFIG_BOARD_RELAY8_PICO 1
#define CONFIG_NODE_SACN 1
#define CONFIG_NODE_RDM 1
#define CONFIG_NODE_SCENES 1
#define CONFIG_NODE_DMX_TOOLS 1
#define CONFIG_NODE_WEB_LOG 1
#define CONFIG_NODE_WEB_LOG_KB 32
#define CONFIG_NODE_MDNS 1
