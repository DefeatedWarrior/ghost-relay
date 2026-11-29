# Output channels: the engine (pure, host-tested), the drivers and the node's
# output groups. Inputs share the header folder (input_driver.h).
idf_component_register(SRCS "output_engine.c" "output_drivers.c" "out_gpio.c"
                       INCLUDE_DIRS "include"
                       REQUIRES board esp_hw_support
                       PRIV_REQUIRES driver hal soc esp_system log heap)
# Outputs off on a panic, before the core dump is written (output_drivers.c)
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_panic_handler")
