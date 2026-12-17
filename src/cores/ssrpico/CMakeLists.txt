cmake_minimum_required(VERSION 3.13)
#set(CMAKE_VERBOSE_MAKEFILE ON CACHE BOOL "ON")

project(retropico-ssriders)

# ssrpico emulator core (external/cores/ssrpico/core): ssrcore static library (+ ssr_m68k, ssr_z80)
if (NOT TARGET ssrcore)
    add_subdirectory(${CMAKE_SOURCE_DIR}/external/cores/ssrpico/core ${CMAKE_BINARY_DIR}/ssrpico-core)
endif ()

# set source files
file(GLOB SSR_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/../*.c*
        ${CMAKE_CURRENT_SOURCE_DIR}/*.c*
)
set(SSR_INCLUDES
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/..
)
set(SSR_FLAGS
        -DMB_SSRPICO
)

####################
# ssrpico binary
####################
add_executable(${PROJECT_NAME} ${SSR_SOURCES})
target_include_directories(${PROJECT_NAME} PUBLIC ${SSR_INCLUDES})
target_compile_definitions(${PROJECT_NAME} PUBLIC ${SSR_FLAGS})
target_link_libraries(${PROJECT_NAME} ssrcore retropico-common)
if (NOT PLATFORM_LINUX)
    target_link_libraries(${PROJECT_NAME} pico_multicore)
endif ()

# test pack (debug builds load res:/romfs/rom.bin when present: put a .ssr file there)
if (CMAKE_BUILD_TYPE STREQUAL "Debug" AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/romfs/rom.bin")
    target_add_resources(${PROJECT_NAME} "romfs/rom.bin")
endif ()

if (NOT PLATFORM_LINUX)
    if (PICO_USE_BOOTLOADER)
        retropico_setup_ld(${PROJECT_NAME} "${CMAKE_SOURCE_DIR}/src/bootloader/memmap_arcade.ld")
        target_compile_definitions(${PROJECT_NAME} PUBLIC ${SSR_FLAGS} PICO_USE_BOOTLOADER)
    else ()
        target_set_pico2d_stuff(${PROJECT_NAME})
    endif ()
endif ()
retropico_export_arcade_core(${PROJECT_NAME} ssr)
