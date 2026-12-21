cmake_minimum_required(VERSION 3.13)
#set(CMAKE_VERBOSE_MAKEFILE ON CACHE BOOL "ON")

project(retropico-cps1)

# cpspico emulator core (external/cores/cpspico/core): cpscore static library (+ cps_m68k, cps_z80)
if (NOT TARGET cpscore)
    add_subdirectory(${CMAKE_SOURCE_DIR}/external/cores/cpspico/core ${CMAKE_BINARY_DIR}/cpspico-core)
endif ()

# set source files
file(GLOB CPS1_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/../*.c*
        ${CMAKE_CURRENT_SOURCE_DIR}/*.c*
)
set(CPS1_INCLUDES
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/..
)
set(CPS1_FLAGS
        -DMB_CPSPICO
)

####################
# cpspico binary
####################
add_executable(${PROJECT_NAME} ${CPS1_SOURCES})
target_include_directories(${PROJECT_NAME} PUBLIC ${CPS1_INCLUDES})
target_compile_definitions(${PROJECT_NAME} PUBLIC ${CPS1_FLAGS})
target_link_libraries(${PROJECT_NAME} cpscore retropico-common)
if (NOT PLATFORM_LINUX)
    target_link_libraries(${PROJECT_NAME} pico_multicore)
endif ()

# test pack (debug builds load res:/romfs/rom.bin when present: put a .cps file there)
# only without the bootloader (a core debugged alone with a probe): with it, the ui picks the game
if (CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PICO_USE_BOOTLOADER AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/romfs/rom.bin")
    target_add_resources(${PROJECT_NAME} "romfs/rom.bin")
endif ()

if (NOT PLATFORM_LINUX)
    if (PICO_USE_BOOTLOADER)
        retropico_setup_ld(${PROJECT_NAME} "${CMAKE_SOURCE_DIR}/src/bootloader/memmap_arcade.ld")
        target_compile_definitions(${PROJECT_NAME} PUBLIC ${CPS1_FLAGS} PICO_USE_BOOTLOADER)
    else ()
        target_set_pico2d_stuff(${PROJECT_NAME})
    endif ()
endif ()
retropico_export_arcade_core(${PROJECT_NAME} cps)
