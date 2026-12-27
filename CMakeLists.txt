# sigil-scope: LTE cell + Sub-GHz wardriving on an ESP32-S3. Receive only (see no_tx.cmake).
#   ./build.sh <board>     (boards: sdkconfig.board.*)
cmake_minimum_required(VERSION 3.22)

# Everything is vendored: no component manager.
set(ENV{IDF_COMPONENT_MANAGER} 0)
set(nm "${CMAKE_CURRENT_LIST_DIR}/third_party/nomodem")
set(EXTRA_COMPONENT_DIRS "${nm}/components/common" "${nm}/components/modem" "${CMAKE_CURRENT_LIST_DIR}/components")
if(NOT BOARD)
  set(BOARD esp32s3)
endif()
set(SDKCONFIG_DEFAULTS "${nm}/components/modem/lte_netif/sdkconfig.lte"
                       "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults"
                       "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.board.${BOARD}")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)
# No home paths in the image.
file(TO_CMAKE_PATH "$ENV{HOME}" home_dir)
file(TO_CMAKE_PATH "$ENV{IDF_PATH}" idf_dir)
foreach(map "${home_dir}=~" "${idf_dir}=/IDF" "${CMAKE_CURRENT_LIST_DIR}=.")
  if(NOT map MATCHES "^=")
    idf_build_set_property(COMPILE_OPTIONS "-ffile-prefix-map=${map}" APPEND)
  endif()
endforeach()
project(sigil-scope)

# NoModem's receive-only check after the link: no LTE transmit code (esp_sdr DAC playback or TX gain) in the image.
add_custom_command(TARGET ${CMAKE_PROJECT_NAME}.elf POST_BUILD
  COMMAND ${CMAKE_COMMAND} -DNM=${CMAKE_NM} -DELF=$<TARGET_FILE:${CMAKE_PROJECT_NAME}.elf>
          -P ${CMAKE_CURRENT_LIST_DIR}/no_tx.cmake)
