cmake_minimum_required(VERSION 3.13)
#set(CMAKE_VERBOSE_MAKEFILE ON CACHE BOOL "ON")

project(retropico-pce)

# pcepico emulator core (external/cores/pcepico/core): pcecore static library
if (NOT TARGET pcecore)
    add_subdirectory(${CMAKE_SOURCE_DIR}/external/cores/pcepico/core ${CMAKE_BINARY_DIR}/pcepico-core)
endif ()

# set source files
file(GLOB PCE_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/../*.c*
        ${CMAKE_CURRENT_SOURCE_DIR}/*.c*
)
set(PCE_INCLUDES
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/..
)
set(PCE_FLAGS
        -DMB_PCEPICO
)

####################
# pcepico binary
####################
add_executable(${PROJECT_NAME} ${PCE_SOURCES})
target_include_directories(${PROJECT_NAME} PUBLIC ${PCE_INCLUDES})
target_compile_definitions(${PROJECT_NAME} PUBLIC ${PCE_FLAGS})
target_link_libraries(${PROJECT_NAME} pcecore retropico-common)
if (NOT PLATFORM_LINUX)
    target_link_libraries(${PROJECT_NAME} pico_multicore)
endif ()

# test rom (debug builds load res:/romfs/rom.bin; put a .pce file there)
# only without the bootloader (a core debugged alone with a probe): with it, the ui picks the game
if (CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PICO_USE_BOOTLOADER AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/romfs/rom.bin")
    target_add_resources(${PROJECT_NAME} "romfs/rom.bin")
endif ()

if (NOT PLATFORM_LINUX)
    if (PICO_USE_BOOTLOADER)
        retropico_setup_ld(${PROJECT_NAME} "${CMAKE_SOURCE_DIR}/src/bootloader/memmap_pce.ld")
        target_compile_definitions(${PROJECT_NAME} PUBLIC ${PCE_FLAGS} PICO_USE_BOOTLOADER)
    else ()
        target_set_pico2d_stuff(${PROJECT_NAME})
    endif ()
endif ()
