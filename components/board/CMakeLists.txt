idf_component_register(SRCS "board_gpio.c" "board_hw.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_hw_support hal
                       PRIV_REQUIRES driver freertos log)
