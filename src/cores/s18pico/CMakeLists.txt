cmake_minimum_required(VERSION 3.13)
#set(CMAKE_VERBOSE_MAKEFILE ON CACHE BOOL "ON")

project(retropico-system18)

# s18pico emulator core (external/cores/s18pico/core): s18core static library (+ s18_m68k, s18_z80)
if (NOT TARGET s18core)
    add_subdirectory(${CMAKE_SOURCE_DIR}/external/cores/s18pico/core ${CMAKE_BINARY_DIR}/s18pico-core)
endif ()

# set source files
file(GLOB S18_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/../*.c*
        ${CMAKE_CURRENT_SOURCE_DIR}/*.c*
)
set(S18_INCLUDES
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/..
)
set(S18_FLAGS
        -DMB_S18PICO
)
# PSRAM (RP2350, QMI CS1), for the games too big for the flash. With PICO_PSRAM (libpico2d, all firmwares) its
# PICO_PSRAM_CS pin is used.
set(RETROPICO_PSRAM_CS 0 CACHE STRING "Arcade cores: PSRAM chip select GPIO (0, 8, 19 or 47), without PICO_PSRAM")
set(P2D_PSRAM ${CMAKE_SOURCE_DIR}/external/misc/libpico2d/src/platforms/pico/psram)
if (NOT PLATFORM_LINUX AND NOT PICO_PSRAM)
    # the PSRAM driver is built into this core
    list(APPEND S18_SOURCES ${P2D_PSRAM}/psram.c ${CMAKE_SOURCE_DIR}/external/misc/libpico2d/external/tlsf/tlsf.c)
    list(APPEND S18_INCLUDES ${P2D_PSRAM} ${CMAKE_SOURCE_DIR}/external/misc/libpico2d/external/tlsf/include)
    list(APPEND S18_FLAGS -DGPIO_PIN_PSRAM_CS=${RETROPICO_PSRAM_CS})
endif ()
option(RETROPICO_S18_STATS "System 18 core: print the time spent on each core" OFF)
if (RETROPICO_S18_STATS)
    list(APPEND S18_FLAGS -DRETROPICO_S18_STATS=1)
endif ()

####################
# s18pico binary
####################
add_executable(${PROJECT_NAME} ${S18_SOURCES})
target_include_directories(${PROJECT_NAME} PUBLIC ${S18_INCLUDES})
target_compile_definitions(${PROJECT_NAME} PUBLIC ${S18_FLAGS})
target_link_libraries(${PROJECT_NAME} s18core retropico-common)
if (NOT PLATFORM_LINUX)
    target_link_libraries(${PROJECT_NAME} pico_multicore)
    # the PSRAM heap is all of the PSRAM (nothing is linked there)
    target_link_options(${PROJECT_NAME} PRIVATE
            -Wl,--defsym=__psram_start__=0x11000000 -Wl,--defsym=__psram_heap_start__=0x11000000)
endif ()

# test pack (debug builds load res:/romfs/rom.bin when present: put a .s18 file there)
# only without the bootloader (a core debugged alone with a probe): with it, the ui picks the game
if (CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PICO_USE_BOOTLOADER AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/romfs/rom.bin")
    target_add_resources(${PROJECT_NAME} "romfs/rom.bin")
endif ()

if (NOT PLATFORM_LINUX)
    if (PICO_USE_BOOTLOADER)
        retropico_setup_ld(${PROJECT_NAME} "${CMAKE_SOURCE_DIR}/src/bootloader/memmap_arcade.ld")
        target_compile_definitions(${PROJECT_NAME} PUBLIC ${S18_FLAGS} PICO_USE_BOOTLOADER)
    else ()
        target_set_pico2d_stuff(${PROJECT_NAME})
    endif ()
endif ()
retropico_export_arcade_core(${PROJECT_NAME} s18)
