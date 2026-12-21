cmake_minimum_required(VERSION 3.13)
#set(CMAKE_VERBOSE_MAKEFILE ON CACHE BOOL "ON")

project(retropico-sms)

# smspico emulator core (external/cores/smspico/core): smscore static library
if (NOT TARGET smscore)
    add_subdirectory(${CMAKE_SOURCE_DIR}/external/cores/smspico/core ${CMAKE_BINARY_DIR}/smspico-core)
endif ()

# set source files
file(GLOB SMS_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/../*.c*
        ${CMAKE_CURRENT_SOURCE_DIR}/*.c*
)
set(SMS_INCLUDES
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/..
)
set(SMS_FLAGS
        -DMB_SMSPICO
)

####################
# smspico binary
####################
add_executable(${PROJECT_NAME} ${SMS_SOURCES})
target_include_directories(${PROJECT_NAME} PUBLIC ${SMS_INCLUDES})
target_compile_definitions(${PROJECT_NAME} PUBLIC ${SMS_FLAGS})
target_link_libraries(${PROJECT_NAME} smscore retropico-common)
if (NOT PLATFORM_LINUX)
    target_link_libraries(${PROJECT_NAME} pico_multicore)
endif ()

# test rom (debug builds load res:/romfs/rom.bin; put a .sms / .gg file there)
# only without the bootloader (a core debugged alone with a probe): with it, the ui picks the game
if (CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PICO_USE_BOOTLOADER AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/romfs/rom.bin")
    target_add_resources(${PROJECT_NAME} "romfs/rom.bin")
endif ()

if (NOT PLATFORM_LINUX)
    if (PICO_USE_BOOTLOADER)
        retropico_setup_ld(${PROJECT_NAME} "${CMAKE_SOURCE_DIR}/src/bootloader/memmap_sms.ld")
        target_compile_definitions(${PROJECT_NAME} PUBLIC ${SMS_FLAGS} PICO_USE_BOOTLOADER)
    else ()
        target_set_pico2d_stuff(${PROJECT_NAME})
    endif ()
endif ()
