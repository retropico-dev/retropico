cmake_minimum_required(VERSION 3.10)

project(retropico-bootloader)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 20)

######################
# bootloader binary
######################
add_executable(${PROJECT_NAME} main.cpp menu.cpp tests.cpp usb_disk.cpp)
# first: its tusb_config.h, not the SDK's
target_include_directories(${PROJECT_NAME} BEFORE PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(${PROJECT_NAME} retropico-common pico2d-skeleton)

if (NOT PLATFORM_LINUX)
    # small: it has a 192 KB bank (memmap_defines.ld), in debug builds too
    target_compile_options(${PROJECT_NAME} PRIVATE -Os)
    # its USB port is the SD card drive, never a console
    target_compile_definitions(${PROJECT_NAME} PRIVATE P2D_NO_STDIO_USB)
    target_link_libraries(${PROJECT_NAME} tinyusb_device pico_unique_id hardware_watchdog hardware_resets)
    retropico_setup_ld(${PROJECT_NAME} "${CMAKE_SOURCE_DIR}/src/bootloader/memmap_flashloader.ld")
    pico_enable_stdio_usb(${PROJECT_NAME} 0)

    # combine the bootloader and apps into one UF2 image
    set(COMPLETE_UF2 ${CMAKE_BINARY_DIR}/retropico.uf2)

    set(RETROPICO_APPS_UF2)
    set(RETROPICO_APPS_DEPS)
    if (RETROPICO_MD)
        list(APPEND RETROPICO_APPS_UF2 ${CMAKE_BINARY_DIR}/src/cores/mdpico/${CMAKE_PROJECT_NAME}-md.uf2)
        list(APPEND RETROPICO_APPS_DEPS ${CMAKE_PROJECT_NAME}-md)
    endif ()
    if (RETROPICO_SNES)
        list(APPEND RETROPICO_APPS_UF2 ${CMAKE_BINARY_DIR}/src/cores/snespico/${CMAKE_PROJECT_NAME}-snes.uf2)
        list(APPEND RETROPICO_APPS_DEPS ${CMAKE_PROJECT_NAME}-snes)
    endif ()
    # in flash order: the PCE slot follows the SNES one
    list(APPEND RETROPICO_APPS_UF2 ${CMAKE_BINARY_DIR}/src/cores/pcepico/${CMAKE_PROJECT_NAME}-pce.uf2)
    list(APPEND RETROPICO_APPS_DEPS ${CMAKE_PROJECT_NAME}-pce)
    list(APPEND RETROPICO_APPS_UF2 ${CMAKE_BINARY_DIR}/src/cores/ngppico/${CMAKE_PROJECT_NAME}-ngp.uf2)
    list(APPEND RETROPICO_APPS_DEPS ${CMAKE_PROJECT_NAME}-ngp)
    list(APPEND RETROPICO_APPS_UF2 ${CMAKE_BINARY_DIR}/src/cores/lynxpico/${CMAKE_PROJECT_NAME}-lynx.uf2)
    list(APPEND RETROPICO_APPS_DEPS ${CMAKE_PROJECT_NAME}-lynx)
    # the arcade cores (cps1, toki) are not in retropico.uf2: they are copied to sd:/cores and
    # written to the arcade bank by the UI when a game needs them

    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_custom_command(OUTPUT ${COMPLETE_UF2}
            DEPENDS ${CMAKE_PROJECT_NAME}-bootloader ${CMAKE_PROJECT_NAME}-ui ${CMAKE_PROJECT_NAME}-nes ${CMAKE_PROJECT_NAME}-gb ${CMAKE_PROJECT_NAME}-sms ${RETROPICO_APPS_DEPS}
            COMMENT "Building full UF2 image"
            COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/uf2tool.py
            -o ${COMPLETE_UF2}
            ${CMAKE_BINARY_DIR}/src/bootloader/${CMAKE_PROJECT_NAME}-bootloader.uf2
            ${CMAKE_BINARY_DIR}/src/ui/${CMAKE_PROJECT_NAME}-ui.uf2
            ${CMAKE_BINARY_DIR}/src/cores/nespico/${CMAKE_PROJECT_NAME}-nes.uf2
            ${CMAKE_BINARY_DIR}/src/cores/gbpico/${CMAKE_PROJECT_NAME}-gb.uf2
            ${CMAKE_BINARY_DIR}/src/cores/smspico/${CMAKE_PROJECT_NAME}-sms.uf2
            ${RETROPICO_APPS_UF2}
    )
    add_custom_target(retropico ALL DEPENDS ${COMPLETE_UF2})
endif ()
