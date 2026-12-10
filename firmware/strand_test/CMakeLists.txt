# StrandTest: every output a different color, number or drip, through the
# PicoLEDs parallel renderer, to find an output that shows another one's data.
# No radio, so it builds for any board (pico2_w or the LED processor board).
add_executable(StrandTest StrandTest.cpp)
pico_set_program_name(StrandTest "StrandTest")
pico_enable_stdio_usb(StrandTest 1)
pico_enable_stdio_uart(StrandTest 1)
target_link_libraries(StrandTest PicoLEDs pico_stdlib pico_rand)
pico_add_extra_outputs(StrandTest)
