cmake_minimum_required(VERSION 3.10)
#set(CMAKE_VERBOSE_MAKEFILE ON CACHE BOOL "ON")

if (NOT PLATFORM_LINUX)
    # default board (v1.1 rev), before the SDK import picks its own default ("pico")
    if (NOT PICO_BOARD)
        set(PICO_BOARD "waveshare_rp2040_plus_16mb" CACHE STRING "" FORCE)
    endif ()
    include(${CMAKE_SOURCE_DIR}/external/misc/libpico2d/src/platforms/pico/cmake/pico_sdk_import.cmake)
endif ()

# pico options
option(PICO_USE_BOOTLOADER "Build bootloader compatible binaries" OFF)
option(PICO_DISPLAY_ST7789_PIO "Pico ST7789 display driver (pio)" ON)
option(PICO_DEBUG_UART "Pico uart debug" OFF)
option(PICO_DEBUG_USB "Pico usb debug" OFF)

# flash layout (src/bootloader/memmap_defines*.ld): release banks by default, bigger ones for Debug.
# The settings and config sectors are the last two before the "flash:" FatFs, which takes the rest of the flash.
if (CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(RETROPICO_MEMMAP_DEFINES memmap_defines_debug.ld)
    set(PICO2D_FLASH_OFFSET_CACHE "0x6a0000" CACHE STRING "" FORCE)   # no raw cache area
    set(PICO2D_FLASH_OFFSET_FATFS "0x6a0000" CACHE STRING "" FORCE)
else ()
    set(RETROPICO_MEMMAP_DEFINES memmap_defines.ld)
    set(PICO2D_FLASH_OFFSET_CACHE "0x2e0000" CACHE STRING "" FORCE)   # no raw cache area
    set(PICO2D_FLASH_OFFSET_FATFS "0x2e0000" CACHE STRING "" FORCE)
endif ()

add_subdirectory(${CMAKE_SOURCE_DIR}/external/misc/libpico2d)

project(retropico)

if (NOT PLATFORM_LINUX)
    # i want all executable located at root of build directory
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR} CACHE STRING "" FORCE)
endif ()

function(retropico_setup_ld target script)
    if (NOT script MATCHES "memmap_flashloader.ld$")
        # bank images: a debugger start boots this image, not the last game (debug_entry.S)
        target_sources(${target} PRIVATE "${CMAKE_SOURCE_DIR}/src/bootloader/debug_entry.S")
        target_link_options(${target} PRIVATE "-Wl,-e,retropico_debug_entry")
    endif ()
    configure_file("${CMAKE_SOURCE_DIR}/src/bootloader/${RETROPICO_MEMMAP_DEFINES}"
            "${CMAKE_CURRENT_BINARY_DIR}/memmap_defines.ld" COPYONLY)

    if (PICO_PLATFORM STREQUAL "rp2040")
        configure_file("${CMAKE_SOURCE_DIR}/src/bootloader/memmap_default_rp2040.ld"
                "${CMAKE_CURRENT_BINARY_DIR}/memmap_default.ld" COPYONLY)
    else () # rp2350
        if (PICO_PSRAM)
            configure_file("${CMAKE_SOURCE_DIR}/src/bootloader/memmap_default_rp2350_psram.ld"
                    "${CMAKE_CURRENT_BINARY_DIR}/memmap_default.ld" COPYONLY)
        else ()
            configure_file("${CMAKE_SOURCE_DIR}/src/bootloader/memmap_default_rp2350.ld"
                    "${CMAKE_CURRENT_BINARY_DIR}/memmap_default.ld" COPYONLY)
        endif ()
    endif ()

    target_set_pico2d_stuff(${target} "${script}")
endfunction()

# microboy-common (common library)
add_subdirectory(src/common)

# microboy-ui (ui binary)
add_subdirectory(src/ui)

# retropico-nes (nespico core)
add_subdirectory(src/cores/nespico)

# retropico-gb (gbpico core)
add_subdirectory(src/cores/gbpico)

# retropico-sms (smspico core)
add_subdirectory(src/cores/smspico)

# retropico-md (mdpico core, RP2350 / Linux: not enough RAM on the RP2040)
if (PLATFORM_LINUX OR NOT PICO_PLATFORM STREQUAL "rp2040")
    set(RETROPICO_MD ON)
    add_subdirectory(src/cores/mdpico)
endif ()

# retropico-pce (pcepico core)
add_subdirectory(src/cores/pcepico)

# retropico-ngp (ngppico core)
add_subdirectory(src/cores/ngppico)

# retropico-lynx (lynxpico core)
add_subdirectory(src/cores/lynxpico)

# retropico-snes (snespico core, RP2350 / Linux: too slow and too big for the RP2040)
if (PLATFORM_LINUX OR NOT PICO_PLATFORM STREQUAL "rp2040")
    set(RETROPICO_SNES ON)
    add_subdirectory(src/cores/snespico)
endif ()

# arcade cores (RP2350 / Linux: they need 520 KB of RAM). Standalone: not in retropico.uf2. Each one is
# exported as <build>/sdcard/cores/<ext>.bin, the extension of its game packs: copy them to sd:/cores.
# The UI writes the core of the game being launched to the arcade bank (src/bootloader/memmap_arcade.ld).
function(retropico_export_arcade_core target ext)
    if (NOT PLATFORM_LINUX AND PICO_USE_BOOTLOADER)
        add_custom_command(TARGET ${target} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_BINARY_DIR}/sdcard/cores
                COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:${target}> ${CMAKE_BINARY_DIR}/sdcard/cores/${ext}.bin
                COMMENT "arcade core: sdcard/cores/${ext}.bin"
                VERBATIM)
        set_property(GLOBAL APPEND PROPERTY RETROPICO_ARCADE_TARGETS ${target})
    endif ()
endfunction()

if (PLATFORM_LINUX OR NOT PICO_PLATFORM STREQUAL "rp2040")
    set(RETROPICO_ARCADE ON)
    add_subdirectory(src/cores/cpspico)     # Capcom CPS1 / CPS1.5 (.cps)
    add_subdirectory(src/cores/cps2pico)    # Capcom CPS2 (.cp2, PSRAM for the bigger games)
    add_subdirectory(src/cores/tokipico)    # Toki, TAD 1989 (.tok)
    add_subdirectory(src/cores/konpico)     # Konami: Sunset Riders, Turtles in Time, Parodius (.kon)
    add_subdirectory(src/cores/s16pico)     # Sega System 16 (.s16)
    add_subdirectory(src/cores/s18pico)     # Sega System 18 (.s18)
    add_subdirectory(src/cores/neopico)     # SNK Neo Geo AES (.neo + .nev, PSRAM)
endif ()

# microboy-bootloader (Linux: only its menu, to work on it; the tests and the USB drive are simulated)
if (PLATFORM_LINUX)
    add_subdirectory(src/bootloader)
elseif (PICO_USE_BOOTLOADER)
    add_subdirectory(src/bootloader)
    # building retropico (the uf2) also builds the arcade cores, so sdcard/cores is always up to date
    get_property(_arcade_targets GLOBAL PROPERTY RETROPICO_ARCADE_TARGETS)
    if (_arcade_targets)
        add_dependencies(retropico ${_arcade_targets})
    endif ()

    # release package (build/release/retropico-<version>-<chip>-<board>-<display>[.zip]): the uf2 and
    # the SD card folders (roms/, saves/, bios/, and cores/ with the arcade cores)
    if (NOT PLATFORM_LINUX)
        set(_systems nes gb sms gg pce ngp lynx)
        if (RETROPICO_MD)
            list(APPEND _systems md)
        endif ()
        if (RETROPICO_SNES)
            list(APPEND _systems snes)
        endif ()
        if (RETROPICO_ARCADE)
            list(APPEND _systems arcade)
        endif ()
        string(REPLACE ";" "," _systems_arg "${_systems}")
        string(REGEX REPLACE "-.*" "" _chip "${PICO_PLATFORM}")    # rp2350-arm-s -> rp2350
        add_custom_target(release
                COMMAND ${CMAKE_COMMAND}
                -DOUT_DIR=${CMAKE_BINARY_DIR}/release -DSOURCE_DIR=${CMAKE_SOURCE_DIR}
                -DBUILD_DIR=${CMAKE_BINARY_DIR} -DPLATFORM=${_chip} -DBOARD=${PICO_BOARD}
                -DDISPLAY=${PICO_DISPLAY_WIDTH}x${PICO_DISPLAY_HEIGHT} "-DSYSTEMS=${_systems_arg}"
                -DARCADE=${RETROPICO_ARCADE}
                -P ${CMAKE_SOURCE_DIR}/cmake/release.cmake
                DEPENDS retropico
                COMMENT "release package"
                VERBATIM)
    endif ()
endif ()
