cmake_minimum_required(VERSION 3.13)

project(retropico-neogeo)

# neopico emulator core (external/cores/neopico/core): neocore static library (+ neo_m68k, neo_z80)
if (NOT TARGET neocore)
    add_subdirectory(${CMAKE_SOURCE_DIR}/external/cores/neopico/core ${CMAKE_BINARY_DIR}/neopico-core)
endif ()

file(GLOB NEO_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/../*.c*
        ${CMAKE_CURRENT_SOURCE_DIR}/*.c*
)
set(NEO_INCLUDES
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/..
)
set(NEO_FLAGS -DMB_NEOPICO)

# PSRAM (RP2350, QMI CS1), for the games split in game.neo + game.nev. Its chip select can be GP0,
# GP8, GP19 or GP47. With PICO_PSRAM (libpico2d, all firmwares) its PICO_PSRAM_CS pin is used.
set(RETROPICO_PSRAM_CS 0 CACHE STRING "Neo Geo core: PSRAM chip select GPIO (0, 8, 19 or 47), without PICO_PSRAM")
set(P2D_PSRAM ${CMAKE_SOURCE_DIR}/external/misc/libpico2d/src/platforms/pico/psram)
if (NOT PLATFORM_LINUX AND NOT PICO_PSRAM)
    # the PSRAM driver is built into this core only (the other firmwares don't use it)
    list(APPEND NEO_SOURCES ${P2D_PSRAM}/psram.c ${CMAKE_SOURCE_DIR}/external/misc/libpico2d/external/tlsf/tlsf.c)
    list(APPEND NEO_INCLUDES ${P2D_PSRAM} ${CMAKE_SOURCE_DIR}/external/misc/libpico2d/external/tlsf/include)
    list(APPEND NEO_FLAGS -DGPIO_PIN_PSRAM_CS=${RETROPICO_PSRAM_CS})
endif ()

add_executable(${PROJECT_NAME} ${NEO_SOURCES})
target_include_directories(${PROJECT_NAME} PUBLIC ${NEO_INCLUDES})
target_compile_definitions(${PROJECT_NAME} PUBLIC ${NEO_FLAGS})
target_link_libraries(${PROJECT_NAME} neocore retropico-common)
if (NOT PLATFORM_LINUX)
    target_link_libraries(${PROJECT_NAME} pico_multicore hardware_dma)
    # the PSRAM heap is all of the PSRAM (nothing is linked there)
    target_link_options(${PROJECT_NAME} PRIVATE
            -Wl,--defsym=__psram_start__=0x11000000 -Wl,--defsym=__psram_heap_start__=0x11000000)
endif ()

# test pack (debug builds load res:/romfs/rom.bin when present: put a .neo file there)
# only without the bootloader (a core debugged alone with a probe): with it, the ui picks the game
if (CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PICO_USE_BOOTLOADER AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/romfs/rom.bin")
    target_add_resources(${PROJECT_NAME} "romfs/rom.bin")
endif ()

if (NOT PLATFORM_LINUX)
    if (PICO_USE_BOOTLOADER)
        retropico_setup_ld(${PROJECT_NAME} "${CMAKE_SOURCE_DIR}/src/bootloader/memmap_arcade.ld")
        target_compile_definitions(${PROJECT_NAME} PUBLIC PICO_USE_BOOTLOADER)
    else ()
        target_set_pico2d_stuff(${PROJECT_NAME})
    endif ()
endif ()
retropico_export_arcade_core(${PROJECT_NAME} neo)
