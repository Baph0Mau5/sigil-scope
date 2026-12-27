idf_component_register(SRCS "app_main.c" "board.c" "bus.c" "config.c" "out.c" "gps.c" "nmea.c" "sigil_proto.c"
                            "sdlog.c" "drive.c"
                            "cells.c" "ble_link.c" "ble_ctl.c" "tasks.c" "region.c"
                       INCLUDE_DIRS "."
                       REQUIRES cellscan esp_sdr sdr_os lte_phy board_xtal
                                esp_driver_gpio esp_driver_spi esp_driver_uart esp_driver_i2c esp_driver_sdspi
                                sdmmc fatfs vfs nvs_flash bt esp_timer esp_hw_support esp_system esp_hal_gpio)
set(nm ${CMAKE_CURRENT_LIST_DIR}/../third_party/nomodem)
target_include_directories(${COMPONENT_LIB} PRIVATE ${nm}/components/common/lte_phy)
# The release version (VERSION at the top of the repo) goes into the image: "sigil-scope/<version>".
file(STRINGS ${CMAKE_CURRENT_LIST_DIR}/../VERSION scope_version LIMIT_COUNT 1)
target_compile_definitions(${COMPONENT_LIB} PRIVATE SCOPE_VERSION="${scope_version}")
