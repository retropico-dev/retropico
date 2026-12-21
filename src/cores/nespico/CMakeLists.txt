cmake_minimum_required(VERSION 3.13)
#set(CMAKE_VERBOSE_MAKEFILE ON CACHE BOOL "ON")

project(retropico-nes)

# nespico emulator core (external/cores/nespico/core): nescore static library
if (NOT TARGET nescore)
    add_subdirectory(${CMAKE_SOURCE_DIR}/external/cores/nespico/core ${CMAKE_BINARY_DIR}/nespico-core)
endif ()

# set source files
file(GLOB NES_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/../*.c*
        ${CMAKE_CURRENT_SOURCE_DIR}/*.c*
)
set(NES_INCLUDES
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/..
)
set(NES_FLAGS
        -DMB_NESPICO
)

####################
# nespico binary
####################
add_executable(${PROJECT_NAME} ${NES_SOURCES})
target_include_directories(${PROJECT_NAME} PUBLIC ${NES_INCLUDES})
target_compile_definitions(${PROJECT_NAME} PUBLIC ${NES_FLAGS})
target_link_libraries(${PROJECT_NAME} nescore retropico-common)
if (NOT PLATFORM_LINUX)
    target_link_libraries(${PROJECT_NAME} pico_multicore)
endif ()

# test rom (debug builds load res:/romfs/rom.bin; put a .nes file there)
# only without the bootloader (a core debugged alone with a probe): with it, the ui picks the game
if (CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PICO_USE_BOOTLOADER AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/romfs/rom.bin")
    target_add_resources(${PROJECT_NAME} "romfs/rom.bin")
endif ()

if (NOT PLATFORM_LINUX)
    if (PICO_USE_BOOTLOADER)
        retropico_setup_ld(${PROJECT_NAME} "${CMAKE_SOURCE_DIR}/src/bootloader/memmap_nes.ld")
        target_compile_definitions(${PROJECT_NAME} PUBLIC ${NES_FLAGS} PICO_USE_BOOTLOADER)
    else ()
        target_set_pico2d_stuff(${PROJECT_NAME})
    endif ()
endif ()
