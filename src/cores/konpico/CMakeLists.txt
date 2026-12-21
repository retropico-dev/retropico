cmake_minimum_required(VERSION 3.13)
#set(CMAKE_VERBOSE_MAKEFILE ON CACHE BOOL "ON")

project(retropico-konami)

# konpico emulator core (external/cores/konpico/core): koncore static library (+ kon_m68k, kon_z80)
if (NOT TARGET koncore)
    add_subdirectory(${CMAKE_SOURCE_DIR}/external/cores/konpico/core ${CMAKE_BINARY_DIR}/konpico-core)
endif ()

# set source files
file(GLOB KON_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/../*.c*
        ${CMAKE_CURRENT_SOURCE_DIR}/*.c*
)
set(KON_INCLUDES
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/..
)
set(KON_FLAGS
        -DMB_KONPICO
)

####################
# konpico binary
####################
add_executable(${PROJECT_NAME} ${KON_SOURCES})
target_include_directories(${PROJECT_NAME} PUBLIC ${KON_INCLUDES})
target_compile_definitions(${PROJECT_NAME} PUBLIC ${KON_FLAGS})
target_link_libraries(${PROJECT_NAME} koncore retropico-common)
if (NOT PLATFORM_LINUX)
    target_link_libraries(${PROJECT_NAME} pico_multicore)
endif ()

# test pack (debug builds load res:/romfs/rom.bin when present: put a .kon file there)
# only without the bootloader (a core debugged alone with a probe): with it, the ui picks the game
if (CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PICO_USE_BOOTLOADER AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/romfs/rom.bin")
    target_add_resources(${PROJECT_NAME} "romfs/rom.bin")
endif ()

if (NOT PLATFORM_LINUX)
    if (PICO_USE_BOOTLOADER)
        retropico_setup_ld(${PROJECT_NAME} "${CMAKE_SOURCE_DIR}/src/bootloader/memmap_arcade.ld")
        target_compile_definitions(${PROJECT_NAME} PUBLIC ${KON_FLAGS} PICO_USE_BOOTLOADER)
    else ()
        target_set_pico2d_stuff(${PROJECT_NAME})
    endif ()
endif ()
retropico_export_arcade_core(${PROJECT_NAME} kon)
