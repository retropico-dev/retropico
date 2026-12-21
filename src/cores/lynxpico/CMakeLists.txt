cmake_minimum_required(VERSION 3.13)
#set(CMAKE_VERBOSE_MAKEFILE ON CACHE BOOL "ON")

project(retropico-lynx)

# lynxpico emulator core (external/cores/lynxpico/core): lynxcore static library
if (NOT TARGET lynxcore)
    add_subdirectory(${CMAKE_SOURCE_DIR}/external/cores/lynxpico/core ${CMAKE_BINARY_DIR}/lynxpico-core)
endif ()

# set source files
file(GLOB LYNX_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/../*.c*
        ${CMAKE_CURRENT_SOURCE_DIR}/*.c*
)
set(LYNX_INCLUDES
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/..
)
set(LYNX_FLAGS
        -DMB_LYNXPICO
)

####################
# lynxpico binary
####################
add_executable(${PROJECT_NAME} ${LYNX_SOURCES})
target_include_directories(${PROJECT_NAME} PUBLIC ${LYNX_INCLUDES})
target_compile_definitions(${PROJECT_NAME} PUBLIC ${LYNX_FLAGS})
target_link_libraries(${PROJECT_NAME} lynxcore retropico-common)
if (NOT PLATFORM_LINUX)
    target_link_libraries(${PROJECT_NAME} pico_multicore)
endif ()

# test rom (debug builds load res:/romfs/rom.bin; put a .lnx file there; the boot ROM still comes from sd:/bios/lynxboot.img)
# only without the bootloader (a core debugged alone with a probe): with it, the ui picks the game
if (CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PICO_USE_BOOTLOADER AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/romfs/rom.bin")
    target_add_resources(${PROJECT_NAME} "romfs/rom.bin")
endif ()

if (NOT PLATFORM_LINUX)
    if (PICO_USE_BOOTLOADER)
        retropico_setup_ld(${PROJECT_NAME} "${CMAKE_SOURCE_DIR}/src/bootloader/memmap_lynx.ld")
        target_compile_definitions(${PROJECT_NAME} PUBLIC ${LYNX_FLAGS} PICO_USE_BOOTLOADER)
    else ()
        target_set_pico2d_stuff(${PROJECT_NAME})
    endif ()
endif ()
