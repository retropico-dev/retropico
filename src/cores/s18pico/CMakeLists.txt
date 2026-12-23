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
