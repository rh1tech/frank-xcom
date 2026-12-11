# frank-xcom — OpenXcom (UFO: Enemy Unknown, Terror From The Deep) for RP2350
# SPDX-License-Identifier: GPL-3.0-or-later
#
# ./build.sh [BOARD]   (BOARD: M2; FRANK_SDK may point at another frank-sdk)
#
# One build: the console on the debug probe's UART (GPIO 0/1), the native USB
# port the keyboard/mouse host. Sound over HDMI, or the I2S DAC
# (-DXCOM_AUDIO=I2S; "~C audio i2s~" switches at run time).
cmake_minimum_required(VERSION 3.19)

set(FRANK_BOARD "M2" CACHE STRING "Board: M2")
set(FRANK_CONSOLE "uart" CACHE STRING "Console: uart (the probe), the native USB is the host")
# I2S by default: with the sound off HDMI the picture is plain DVI, which
# every monitor shows (frank-sdk); a board without a DAC plays on HDMI
set(XCOM_AUDIO "I2S" CACHE STRING "Sound output at boot: HDMI or I2S")
set_property(CACHE XCOM_AUDIO PROPERTY STRINGS HDMI I2S)
if(NOT FRANK_SDK)
    set(FRANK_SDK ${CMAKE_CURRENT_LIST_DIR}/frank-sdk)
endif()
include(${FRANK_SDK}/cmake/board.cmake)
include(${FRANK_SDK_DIR}/pico_sdk_import.cmake)

# OpenXcom and yaml-cpp throw, and OpenXcom uses dynamic_cast
set(PICO_CXX_ENABLE_EXCEPTIONS 1)
set(PICO_CXX_ENABLE_RTTI 1)

project(frank_xcom C CXX ASM)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
pico_sdk_init()

add_subdirectory(${FRANK_SDK_DIR} frank-sdk)

file(READ ${CMAKE_CURRENT_LIST_DIR}/version.txt FW_VERSION)
string(STRIP "${FW_VERSION}" FW_VERSION)

include(${CMAKE_CURRENT_LIST_DIR}/cmake/xcom_sources.cmake)

add_executable(frank_xcom ${XCOM_SOURCES} src/port/fs.c src/port/libc_extra.c src/port/fcache.c
    src/port/xcfg.c src/port/xui_screens.cpp src/port/font6x8.c)
target_include_directories(frank_xcom PRIVATE ${XCOM_INCLUDES})
target_compile_definitions(frank_xcom PRIVATE ${XCOM_DEFINES}
    FW_NAME="frank-xcom" FW_VERSION="${FW_VERSION}" XCOM_AUDIO=FRANK_AUDIO_${XCOM_AUDIO}
    PICO_DEBUG_MALLOC=1 PICO_DEBUG_MALLOC_LOW_WATER=0xffffffff   # a failed allocation prints its size
    FRANK_SRAM_SMALL=0
    PICO_MALLOC_PANIC=0)   # the heap in PSRAM: SRAM stays free for C++ exceptions (SRAM only) and hot buffers
target_compile_options(frank_xcom PRIVATE -O2 -fno-math-errno $<$<COMPILE_LANGUAGE:CXX>:-Wno-psabi>)
target_link_libraries(frank_xcom frank_video frank_audio frank_storage frank_input pico_rand)
frank_firmware(frank_xcom NAME frank-xcom)
