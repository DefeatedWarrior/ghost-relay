idf_component_register(
    SRCS "main.c" "app_routing.c" "app_artnet.c" "app_config.c" "app_indicator.c" "app_boot_guard.c" "app_outputs.c" "app_power_reset.c"
    INCLUDE_DIRS "."
    REQUIRES driver storage_manager config_manager led_manager network_manager dmx_handler
             artnet_receiver sacn_receiver merge_engine web_server diag board serial_setup outputs
             lwip esp_wifi esp_timer app_update nvs_flash mdns json
)
