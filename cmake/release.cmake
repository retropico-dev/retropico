# Release package, run by the "release" target (cmake -P). Makes
#   <OUT_DIR>/<name>/          retropico.uf2 + sdcard/ (folders to copy to the SD card)
#   <OUT_DIR>/<name>.zip
# Inputs (-D): OUT_DIR, SOURCE_DIR, BUILD_DIR, PLATFORM, BOARD, DISPLAY, SYSTEMS (","-list of the
# roms/saves folders), ARCADE (ON: copy the arcade cores of BUILD_DIR/sdcard/cores)
cmake_minimum_required(VERSION 3.18)

# version: the git tag (or commit) of the sources, set when the target runs
execute_process(COMMAND git describe --tags --always --dirty
        WORKING_DIRECTORY ${SOURCE_DIR} OUTPUT_VARIABLE version OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET RESULT_VARIABLE rc)
if (NOT rc EQUAL 0 OR version STREQUAL "")
    set(version "dev")
endif ()

set(name "retropico-${version}-${PLATFORM}-${BOARD}-${DISPLAY}")
set(dir "${OUT_DIR}/${name}")
file(REMOVE_RECURSE "${dir}" "${dir}.zip")

file(COPY "${BUILD_DIR}/retropico.uf2" DESTINATION "${dir}")
string(REPLACE "," ";" SYSTEMS "${SYSTEMS}")
foreach (s ${SYSTEMS})
    file(MAKE_DIRECTORY "${dir}/sdcard/roms/${s}" "${dir}/sdcard/saves/${s}")
endforeach ()
file(MAKE_DIRECTORY "${dir}/sdcard/bios")
if (ARCADE)
    file(GLOB cores "${BUILD_DIR}/sdcard/cores/*.bin")
    if (NOT cores)
        message(FATAL_ERROR "release: no arcade core in ${BUILD_DIR}/sdcard/cores")
    endif ()
    file(COPY ${cores} DESTINATION "${dir}/sdcard/cores")
endif ()
set(arcade_txt "")
if (ARCADE)
    set(arcade_txt "
Arcade games (Capcom CPS1, Toki, Konami, Sega System 18, Neo Geo) go in roms/arcade as packs made on a PC with each
core's pack tool (see the retropico README). sdcard/cores holds the arcade cores: keep it on the card.
")
endif ()
file(WRITE "${dir}/README.txt" "retropico ${version}
${PLATFORM}, ${BOARD}, ${DISPLAY} display

1. Flash retropico.uf2: hold BOOTSEL while plugging the board in (or hold a direction key at power-on
   and pick BOOTLOADER), then copy retropico.uf2 to the RP2040/RP2350 drive that shows up.
2. Copy the content of the sdcard folder to the root of a FAT32 SD card.
3. Put your games in sdcard/roms/<system> (zipped console roms work too), and the BIOS files the
   systems need in bios/ (Neo Geo Pocket: ngp.bin, Lynx: lynxboot.img).
${arcade_txt}
https://github.com/retropico-dev/retropico
")

# zipped from OUT_DIR: paths inside start with <name>/ (empty folders are kept)
execute_process(COMMAND ${CMAKE_COMMAND} -E tar cf "${name}.zip" --format=zip "${name}"
        WORKING_DIRECTORY "${OUT_DIR}" RESULT_VARIABLE rc)
if (NOT rc EQUAL 0)
    message(FATAL_ERROR "release: could not create ${name}.zip")
endif ()
message(STATUS "release: ${dir}.zip")
