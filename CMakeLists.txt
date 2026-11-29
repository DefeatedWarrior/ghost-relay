# Minimum CMake version
cmake_minimum_required(VERSION 3.5)

# Registry components (mdns, littlefs, led_strip; see main/idf_component.yml)
# are fetched into managed_components/ and added by the component manager,
# so they must not be listed in EXTRA_COMPONENT_DIRS (that breaks a clean
# checkout, where the folder doesn't exist yet).

# Firmware version (shown in the web UI, ArtPollReply and the OTA image).
# Ghost Relay numbers its own releases; it started from Ghostlight 1.2.1.
set(PROJECT_VER "1.0.0-beta.1")

# Board: tools/build.sh <board> passes SDKCONFIG_DEFAULTS for the board it
# builds. Plain `idf.py build` (no SDKCONFIG_DEFAULTS given) builds
# relay8-pico, the 8-relay unit. See docs/DEVELOPING.md.
if(NOT DEFINED SDKCONFIG_DEFAULTS AND NOT DEFINED ENV{SDKCONFIG_DEFAULTS})
    set(SDKCONFIG_DEFAULTS "sdkconfig.defaults;boards/relay8-pico/sdkconfig.defaults")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# lwIP counts one multicast membership per group per network interface, 8 in
# all by default. Ethernet, Wi-Fi and the node's own AP each hold the
# all-systems and mDNS groups, and sACN joins every output universe, the sync
# universes its sources use and the discovery universe on each of them.
idf_build_set_property(COMPILE_DEFINITIONS "MEMP_NUM_IGMP_GROUP=24" APPEND)

project(ghost-relay)

# Warnings fail the build. ESP-IDF compiles with -Werror=all but turns
# unused-function, unused-variable, unused-but-set-variable and
# deprecated-declarations back into plain warnings, which then only scroll
# past. Make every warning an error in this repository's own components
# (main/ and components/, the vendored esp_dmx included). ESP-IDF's and the
# registry's components (managed_components/) keep their own flags.
idf_build_get_property(build_components BUILD_COMPONENTS)
foreach(comp ${build_components})
    idf_component_get_property(comp_dir ${comp} COMPONENT_DIR)
    idf_component_get_property(comp_lib ${comp} COMPONENT_LIB)
    string(FIND "${comp_dir}/" "${CMAKE_SOURCE_DIR}/components/" in_components)
    string(FIND "${comp_dir}/" "${CMAKE_SOURCE_DIR}/main/" in_main)
    if((in_components EQUAL 0 OR in_main EQUAL 0) AND TARGET ${comp_lib})
        get_target_property(comp_type ${comp_lib} TYPE)
        if(NOT comp_type STREQUAL "INTERFACE_LIBRARY")
            target_compile_options(${comp_lib} PRIVATE
                -Werror -Werror=unused-function -Werror=unused-variable
                -Werror=unused-but-set-variable -Werror=deprecated-declarations)
        endif()
    endif()
endforeach()

# The build date and time in the app description are __DATE__ and __TIME__ in
# ESP-IDF's esp_app_desc.c, which an incremental build doesn't recompile: write
# them each time the app is linked (before the image is made from the ELF)
if(CONFIG_APP_COMPILE_TIME_DATE)
    idf_build_get_property(python PYTHON)
    idf_build_get_property(app_elf EXECUTABLE)
    add_custom_command(TARGET ${app_elf} POST_BUILD
        COMMAND ${python} ${CMAKE_SOURCE_DIR}/tools/stamp_build_date.py
                $<TARGET_FILE:${app_elf}> ${CMAKE_PROJECT_NAME}
        VERBATIM)
endif()
