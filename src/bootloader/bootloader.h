//
// retropico's bootloader: what the bootloader, the UI and the cores share (see main.cpp)
//

#ifndef BOOTLOADER_H
#define BOOTLOADER_H

#include <stdint.h>

// the boot settings (retropico_boot.h) are in the sector just before libpico2d's
// "FLASH_TARGET_OFFSET_CACHE", see "../../external/misc/libpico2d/src/platforms/pico/storage/flash.h"
#ifndef FLASH_TARGET_OFFSET_CACHE                       // set by CMake, see retropico's CMakeLists.txt
#define FLASH_TARGET_OFFSET_CACHE ((1024 * 1024) * 5)
#endif
#define FLASH_TARGET_OFFSET_CONFIG (FLASH_TARGET_OFFSET_CACHE - FLASH_SECTOR_SIZE)
// the settings of the UI and the cores (retropico_config.h): the sector before
#define FLASH_TARGET_OFFSET_SETTINGS (FLASH_TARGET_OFFSET_CONFIG - FLASH_SECTOR_SIZE)

// Reboot requests to the bootloader (watchdog scratch 0: kept by a reboot, cleared by a power cycle)
static const uint32_t FLASH_MAGIC_UI = 0xc5ae52a1;      // start the UI
static const uint32_t FLASH_MAGIC_CORE = 0xc5ae52a2;    // start the current game's core (no menu keys)
static const uint32_t FLASH_MAGIC_MENU = 0xc5ae52a3;    // open the menu
static const uint32_t FLASH_MAGIC_TEST = 0xc5ae52a4;    // speed test in progress, scratch 1-2: its state
// set by debug_entry.S when a debugger starts an image: scratch 1 = its vector table
static const uint32_t FLASH_MAGIC_DEBUG = 0xc5ae52ab;

// the flash banks (memmap_defines*.ld): the address of these symbols is a flash offset
extern void *__UI_START;
extern void *__NES_START;
extern void *__GB_START;
extern void *__SMS_START;
extern void *__MD_START;
extern void *__SNES_START;
extern void *__PCE_START;
extern void *__NGP_START;
extern void *__LYNX_START;
extern void *__ARCADE_START;
extern void *__FLASHLOADER_END;

#endif // BOOTLOADER_H
