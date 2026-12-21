cmake_minimum_required(VERSION 3.13)
#set(CMAKE_VERBOSE_MAKEFILE ON CACHE BOOL "ON")

project(retropico-snes)

# snespico emulator core (external/cores/snespico/core): snescore static library
if (NOT TARGET snescore)
    add_subdirectory(${CMAKE_SOURCE_DIR}/external/cores/snespico/core ${CMAKE_BINARY_DIR}/snespico-core)
endif ()

# set source files
file(GLOB SNES_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/../*.c*
        ${CMAKE_CURRENT_SOURCE_DIR}/*.c*
)
set(SNES_INCLUDES
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/..
)
set(SNES_FLAGS
        -DMB_SNESPICO
)
# Super FX profiling lines on the console every 2 s (core 0 / core 1 breakdown). Off by default:
# printing them over USB serial blocks the emulation long enough to cost a few frames.
option(RETROPICO_SNES_STATS "SNES core: print Super FX profiling stats" OFF)
if (RETROPICO_SNES_STATS)
    list(APPEND SNES_FLAGS -DRETROPICO_SNES_STATS=1)
endif ()

####################
# snespico binary
####################
add_executable(${PROJECT_NAME} ${SNES_SOURCES})
target_include_directories(${PROJECT_NAME} PUBLIC ${SNES_INCLUDES})
target_compile_definitions(${PROJECT_NAME} PUBLIC ${SNES_FLAGS})
target_link_libraries(${PROJECT_NAME} snescore retropico-common)
if (NOT PLATFORM_LINUX)
    target_link_libraries(${PROJECT_NAME} pico_multicore)
endif ()

# test rom (debug builds load res:/romfs/rom.bin), only without the bootloader (a core debugged alone
# with a probe): with it, the ui picks the game
if (CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PICO_USE_BOOTLOADER AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/romfs/rom.bin")
    target_add_resources(${PROJECT_NAME} "romfs/rom.bin")
endif ()

if (NOT PLATFORM_LINUX)
    if (PICO_USE_BOOTLOADER)
        retropico_setup_ld(${PROJECT_NAME} "${CMAKE_SOURCE_DIR}/src/bootloader/memmap_snes.ld")
        target_compile_definitions(${PROJECT_NAME} PUBLIC ${SNES_FLAGS} PICO_USE_BOOTLOADER)
    else ()
        target_set_pico2d_stuff(${PROJECT_NAME})
    endif ()
endif ()
