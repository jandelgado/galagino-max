# PIO DVI test image (dvi_pio_test.cpp) for boards whose HDMI socket is not
# on the HSTX pins. Build: ./build.sh [board], board as in src/boards/.
cmake_minimum_required(VERSION 3.13)

set(GALAGINO_BOARD waveshare_rp2350_pizero CACHE STRING "waveshare_rp2350_pizero")
if(GALAGINO_BOARD STREQUAL "waveshare_rp2350_pizero")
  set(PICO_BOARD waveshare_rp2350_pizero)
else()
  message(FATAL_ERROR "unknown GALAGINO_BOARD ${GALAGINO_BOARD}")
endif()
set(PICO_BOARD_HEADER_DIRS ${CMAKE_CURRENT_LIST_DIR}/../boards)
set(PICO_PLATFORM rp2350-arm-s CACHE STRING "")

include(${CMAKE_CURRENT_LIST_DIR}/../pico_sdk_import.cmake)

project(dvi_pio_test C CXX ASM)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 11)
pico_sdk_init()

set(GALAGINO_SRC ${CMAKE_CURRENT_LIST_DIR}/../../../src)

add_executable(dvi_pio_test dvi_pio_test.cpp)
pico_generate_pio_header(dvi_pio_test ${GALAGINO_SRC}/hal/rp2350/pio/tmds_serialiser.pio)
# the TMDS pins come from the galagino board profile
target_compile_definitions(dvi_pio_test PRIVATE HAL_RP2350
  BOARD_PROFILE="${GALAGINO_SRC}/boards/${GALAGINO_BOARD}.h")
target_include_directories(dvi_pio_test PRIVATE ${GALAGINO_SRC})
target_link_libraries(dvi_pio_test PRIVATE pico_stdlib hardware_pio hardware_dma)
pico_enable_stdio_usb(dvi_pio_test 1)
pico_enable_stdio_uart(dvi_pio_test 0)
pico_add_extra_outputs(dvi_pio_test)
