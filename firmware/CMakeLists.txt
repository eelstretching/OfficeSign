# OfficeSign talks Bluetooth through the CYW43 radio, so it can only be built
# for boards that have one (pico_w, pico2_w).
if (NOT PICO_CYW43_SUPPORTED)
  message(FATAL_ERROR "OfficeSign needs a board with a CYW43 wireless chip (pico_w or pico2_w); PICO_BOARD is ${PICO_BOARD}")
endif()

# Which commit the firmware was built from, for S: a header rewritten (only
# when it changes) at every build, not just at configure time.
set(SIGN_VERSION_H ${CMAKE_CURRENT_BINARY_DIR}/generated/sign_version.h)
add_custom_target(SignVersionHeader
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_LIST_DIR}/..
            -DOUT=${SIGN_VERSION_H} -P ${CMAKE_CURRENT_LIST_DIR}/cmake/SignVersion.cmake
    BYPRODUCTS ${SIGN_VERSION_H}
    COMMENT "OfficeSign: build version")

add_executable(OfficeSign
    OfficeSign.cpp
    SignLog.cpp
    SignHealth.cpp
    SignClock.cpp
    SignConsole.cpp
    savers/Drips.cpp
    savers/Snake.cpp
    savers/SideTetris.cpp
    savers/DaliClock.cpp
    savers/SandClock.cpp
    WireFormat.cpp
    SignMessage.cpp
    Mailbox.cpp
    BtReadySignal.cpp
    BluetoothServer.cpp
    ModeController.cpp
    ClockWeatherAnimation.cpp
    MeetingModeAnimation.cpp
)

pico_set_program_name(OfficeSign "OfficeSign")
pico_set_program_version(OfficeSign "0.1")

# USB serial for the console (`?`), and the UART too.
pico_enable_stdio_uart(OfficeSign 1)
pico_enable_stdio_usb(OfficeSign 1)

# Our own files build with -Wall -Wextra, warning-free. (Only ours: the SDK's
# Bluetooth sources compile as part of this target too, and aren't clean.)
get_target_property(SIGN_SOURCES OfficeSign SOURCES)
set_source_files_properties(${SIGN_SOURCES} PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra")
add_dependencies(OfficeSign SignVersionHeader)

# btstack_config.h, our own headers and the generated version header.
target_include_directories(OfficeSign PRIVATE
  ${CMAKE_CURRENT_LIST_DIR}
  ${CMAKE_CURRENT_BINARY_DIR}/generated
)
# WiFi, if firmware/wifi_secrets.cmake (gitignored; see
# wifi_secrets.cmake.example) names any networks. It's a bonus: the sign
# joins when it can (home, a phone hotspot) for NTP and commands over TCP, and
# everything else works without it.
include(${CMAKE_CURRENT_LIST_DIR}/wifi_secrets.cmake OPTIONAL)
set(SIGN_WIFI_COUNT 0)
set(SIGN_WIFI_NETWORKS_C "")
foreach(i 1 2 3)
  if(DEFINED SIGN_WIFI_SSID_${i} AND NOT SIGN_WIFI_SSID_${i} STREQUAL "")
    # Into a generated header as C strings, quotes and backslashes escaped
    # (as MegaTree does), not as -D options that mangle them.
    foreach(v SSID PASSWORD)
      set(s "${SIGN_WIFI_${v}_${i}}")
      string(REPLACE "\\" "\\\\" s "${s}")
      string(REPLACE "\"" "\\\"" s "${s}")
      set(${v}_C "${s}")
    endforeach()
    string(APPEND SIGN_WIFI_NETWORKS_C "    {\"${SSID_C}\", \"${PASSWORD_C}\"},\n")
    math(EXPR SIGN_WIFI_COUNT "${SIGN_WIFI_COUNT} + 1")
    message(STATUS "OfficeSign: WiFi network ${i}: ${SIGN_WIFI_SSID_${i}}")
  endif()
endforeach()

if(SIGN_WIFI_COUNT GREATER 0)
  file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/generated/sign_wifi_secrets.h
       "// Generated from firmware/wifi_secrets.cmake. Not in git.\n#pragma once\n"
       "static const struct { const char* ssid; const char* password; } kWifiNetworks[] = {\n"
       "${SIGN_WIFI_NETWORKS_C}};\n")
  target_sources(OfficeSign PRIVATE SignWifi.cpp)
  target_compile_definitions(OfficeSign PRIVATE SIGN_WIFI=1)
  target_link_libraries(OfficeSign pico_cyw43_arch_lwip_threadsafe_background pico_lwip_mdns)
  # SignWifi.cpp is ours too: warning-free under -Wall -Wextra.
  set_source_files_properties(SignWifi.cpp PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra")
else()
  message(STATUS "OfficeSign: no WiFi networks (firmware/wifi_secrets.cmake), so Bluetooth and USB only")
  target_compile_definitions(OfficeSign PRIVATE SIGN_WIFI=0)
  target_link_libraries(OfficeSign pico_cyw43_arch_none)
endif()

target_link_libraries(OfficeSign
  PicoLEDs
  pico_btstack_cyw43
  pico_btstack_ble
  pico_multicore
  pico_aon_timer
  hardware_i2c
  hardware_watchdog
  hardware_dma
  hardware_pio
  hardware_timer
  hardware_clocks
  pico_stdlib
  pico_rand
)

pico_btstack_make_gatt_header(OfficeSign PRIVATE
  ${CMAKE_CURRENT_LIST_DIR}/OfficeSign.gatt
)

pico_add_extra_outputs(OfficeSign)
