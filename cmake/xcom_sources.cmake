# frank-xcom — the sources both builds share (the board's CMakeLists.txt and host/)
# SPDX-License-Identifier: GPL-3.0-or-later
set(XCOM_DIR ${CMAKE_CURRENT_LIST_DIR}/..)

# OpenXcom: everything but its own main() (src/port/main.cpp stands in) and
# the OpenGL path; the scalers are dropped by Zoom.cpp (FRANK_XCOM)
file(GLOB_RECURSE OXC_SOURCES CONFIGURE_DEPENDS ${XCOM_DIR}/openxcom/src/*.cpp)
list(FILTER OXC_SOURCES EXCLUDE REGEX "/openxcom/src/(main|Engine/OpenGL)\\.cpp$")
list(FILTER OXC_SOURCES EXCLUDE REGEX "/openxcom/src/Engine/Scalers/")

file(GLOB YAML_SOURCES CONFIGURE_DEPENDS ${XCOM_DIR}/third_party/yaml-cpp/src/*.cpp)

set(XCOM_SOURCES
    ${OXC_SOURCES}
    ${YAML_SOURCES}
    ${XCOM_DIR}/third_party/SDL_gfx/SDL_gfxPrimitives.c
    ${XCOM_DIR}/third_party/SDL_gfx/SDL_gfxBlitFunc.c
    ${XCOM_DIR}/src/sdl/fsdl.c
    ${XCOM_DIR}/src/sdl/img.c
    ${XCOM_DIR}/src/mixer/mixer.c
    ${XCOM_DIR}/src/port/main.cpp
    ${XCOM_DIR}/src/port/plat.c
    ${XCOM_DIR}/src/port/console.c
    ${XCOM_DIR}/src/port/harness.c
    ${XCOM_DIR}/src/port/flash_assets.cpp
    ${XCOM_DIR}/src/port/alloc_trace.cpp
    ${XCOM_DIR}/src/port/xui_draw.cpp
    ${XCOM_DIR}/src/port/xui_pages.cpp)

set(XCOM_INCLUDES
    ${XCOM_DIR}/src/sdl/include
    ${XCOM_DIR}/src/sdl
    ${XCOM_DIR}/src/mixer/include
    ${XCOM_DIR}/src/port
    ${XCOM_DIR}/third_party/SDL_gfx
    ${XCOM_DIR}/third_party/yaml-cpp/include)
if(PICO_ON_DEVICE)
    list(APPEND XCOM_INCLUDES ${XCOM_DIR}/src/port/compat)   # <dirent.h> on FatFs (fs.c)
endif()

set(XCOM_DEFINES FRANK_XCOM=1 FRANK_XCOM_TRACE=1 __NO_OPENGL=1 NDEBUG=1 YAML_CPP_STATIC_DEFINE=1)
