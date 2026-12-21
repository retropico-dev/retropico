cmake_minimum_required(VERSION 3.13)
#set(CMAKE_VERBOSE_MAKEFILE ON CACHE BOOL "ON")

project(retropico-ngp)

# ngppico emulator core (external/cores/ngppico/core): ngpcore static library
if (NOT TARGET ngpcore)
    add_subdirectory(${CMAKE_SOURCE_DIR}/external/cores/ngppico/core ${CMAKE_BINARY_DIR}/ngppico-core)
endif ()

# set source files
file(GLOB NGP_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/../*.c*
        ${CMAKE_CURRENT_SOURCE_DIR}/*.c*
)
set(NGP_INCLUDES
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/..
)
set(NGP_FLAGS
        -DMB_NGPPICO
)

####################
# ngppico binary
####################
add_executable(${PROJECT_NAME} ${NGP_SOURCES})
target_include_directories(${PROJECT_NAME} PUBLIC ${NGP_INCLUDES})
target_compile_definitions(${PROJECT_NAME} PUBLIC ${NGP_FLAGS})
target_link_libraries(${PROJECT_NAME} ngpcore retropico-common)
if (NOT PLATFORM_LINUX)
    target_link_libraries(${PROJECT_NAME} pico_multicore)
endif ()

# test rom (debug builds load res:/romfs/rom.bin; put a .ngc / .ngp file there; the BIOS still comes from sd:/bios/ngp.bin)
# only without the bootloader (a core debugged alone with a probe): with it, the ui picks the game
if (CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PICO_USE_BOOTLOADER AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/romfs/rom.bin")
    target_add_resources(${PROJECT_NAME} "romfs/rom.bin")
endif ()

if (NOT PLATFORM_LINUX)
    if (PICO_USE_BOOTLOADER)
        retropico_setup_ld(${PROJECT_NAME} "${CMAKE_SOURCE_DIR}/src/bootloader/memmap_ngp.ld")
        target_compile_definitions(${PROJECT_NAME} PUBLIC ${NGP_FLAGS} PICO_USE_BOOTLOADER)
    else ()
        target_set_pico2d_stuff(${PROJECT_NAME})
    endif ()
endif ()
