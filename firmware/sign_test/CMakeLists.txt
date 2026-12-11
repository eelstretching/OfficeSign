# SignTest: wiring and mapping checks for the office sign over USB serial
# (panel counts, one panel, corners, canvas). No radio.
add_executable(SignTest SignTest.cpp)
pico_set_program_name(SignTest "SignTest")
pico_enable_stdio_usb(SignTest 1)
pico_enable_stdio_uart(SignTest 1)
target_include_directories(SignTest PRIVATE ${CMAKE_CURRENT_LIST_DIR}/..)
target_link_libraries(SignTest PicoLEDs pico_stdlib)
pico_add_extra_outputs(SignTest)
