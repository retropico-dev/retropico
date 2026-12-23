cmake_minimum_required(VERSION 3.13)
#set(CMAKE_VERBOSE_MAKEFILE ON CACHE BOOL "ON")

project(retropico-system16)

# s16pico emulator core (external/cores/s16pico/core): s16core static library (+ s16_m68k, s16_z80)
if (NOT TARGET s16core)
    add_subdirectory(${CMAKE_SOURCE_DIR}/external/cores/s16pico/core ${CMAKE_BINARY_DIR}/s16pico-core)
endif ()

# set source files
file(GLOB S16_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/../*.c*
        ${CMAKE_CURRENT_SOURCE_DIR}/*.c*
)
set(S16_INCLUDES
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/..
)
set(S16_FLAGS
        -DMB_S16PICO
)
# PSRAM (RP2350, QMI CS1), for the work RAM of the System 16C (Fantasy Zone II). With PICO_PSRAM (libpico2d, all firmwares) its
# PICO_PSRAM_CS pin is used.
set(RETROPICO_PSRAM_CS 0 CACHE STRING "Arcade cores: PSRAM chip select GPIO (0, 8, 19 or 47), without PICO_PSRAM")
set(P2D_PSRAM ${CMAKE_SOURCE_DIR}/external/misc/libpico2d/src/platforms/pico/psram)
if (NOT PLATFORM_LINUX AND NOT PICO_PSRAM)
    # the PSRAM driver is built into this core
    list(APPEND S16_SOURCES ${P2D_PSRAM}/psram.c ${CMAKE_SOURCE_DIR}/external/misc/libpico2d/external/tlsf/tlsf.c)
    list(APPEND S16_INCLUDES ${P2D_PSRAM} ${CMAKE_SOURCE_DIR}/external/misc/libpico2d/external/tlsf/include)
    list(APPEND S16_FLAGS -DGPIO_PIN_PSRAM_CS=${RETROPICO_PSRAM_CS})
endif ()
option(RETROPICO_S16_STATS "System 16 core: print the time spent on each core" OFF)
if (RETROPICO_S16_STATS)
    list(APPEND S16_FLAGS -DRETROPICO_S16_STATS=1)
endif ()

####################
# s16pico binary
####################
add_executable(${PROJECT_NAME} ${S16_SOURCES})
target_include_directories(${PROJECT_NAME} PUBLIC ${S16_INCLUDES})
target_compile_definitions(${PROJECT_NAME} PUBLIC ${S16_FLAGS})
target_link_libraries(${PROJECT_NAME} s16core retropico-common)
if (NOT PLATFORM_LINUX)
    target_link_libraries(${PROJECT_NAME} pico_multicore)
    # the PSRAM heap is all of the PSRAM (nothing is linked there)
    target_link_options(${PROJECT_NAME} PRIVATE
            -Wl,--defsym=__psram_start__=0x11000000 -Wl,--defsym=__psram_heap_start__=0x11000000)
endif ()

# test pack (debug builds load res:/romfs/rom.bin when present: put a .s16 file there)
# only without the bootloader (a core debugged alone with a probe): with it, the ui picks the game
if (CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PICO_USE_BOOTLOADER AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/romfs/rom.bin")
    target_add_resources(${PROJECT_NAME} "romfs/rom.bin")
endif ()

if (NOT PLATFORM_LINUX)
    if (PICO_USE_BOOTLOADER)
        retropico_setup_ld(${PROJECT_NAME} "${CMAKE_SOURCE_DIR}/src/bootloader/memmap_arcade.ld")
        target_compile_definitions(${PROJECT_NAME} PUBLIC ${S16_FLAGS} PICO_USE_BOOTLOADER)
    else ()
        target_set_pico2d_stuff(${PROJECT_NAME})
    endif ()
endif ()
retropico_export_arcade_core(${PROJECT_NAME} s16)
