//****************************************************************************
// Copyright 2021 Richard Hulme
//
// SPDX-License-Identifier: BSD-3-Clause
//
// Flashloader for the RP2040

#ifndef FLASHLOADER_H
#define FLASHLOADER_H

#include <stdint.h>

// put bootloader "settings" just before libpico2d "FLASH_TARGET_OFFSET_CACHE"
// see "../../external/misc/libpico2d/src/platforms/pico/storage/flash.h"
#ifndef FLASH_TARGET_OFFSET_CACHE                       // set by CMake, see retropico's CMakeLists.txt
#define FLASH_TARGET_OFFSET_CACHE ((1024 * 1024) * 5)
#endif
#define FLASH_TARGET_OFFSET_CONFIG (FLASH_TARGET_OFFSET_CACHE - FLASH_SECTOR_SIZE)

// randomly picked numbers
static const uint32_t FLASH_MAGIC1 = 0x8ecd5efb;
static const uint32_t FLASH_MAGIC2 = 0xc5ae52a0;
static const uint32_t FLASH_MAGIC_UI = 0xc5ae52a1;
static const uint32_t FLASH_MAGIC_NES = 0xc5ae52a2;
static const uint32_t FLASH_MAGIC_GB = 0xc5ae52a3;
static const uint32_t FLASH_MAGIC_SMS = 0xc5ae52a4;
static const uint32_t FLASH_MAGIC_MD = 0xc5ae52a5;
static const uint32_t FLASH_MAGIC_SNES = 0xc5ae52a6;
static const uint32_t FLASH_MAGIC_PCE = 0xc5ae52a7;
static const uint32_t FLASH_MAGIC_NGP = 0xc5ae52a8;
static const uint32_t FLASH_MAGIC_LYNX = 0xc5ae52a9;
static const uint32_t FLASH_MAGIC_ARCADE = 0xc5ae52aa;
// set by debug_entry.S when a debugger starts an image: scratch 1 = its vector table
static const uint32_t FLASH_MAGIC_DEBUG = 0xc5ae52ab;

static const uint32_t FLASH_APP_UPDATED = 0xe3fa4ef2; // app has been updated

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

#ifndef __LINUX__
typedef struct __packed __aligned(4) {
    uint32_t magic1;
    uint32_t magic2;
    uint32_t length;
    uint32_t crc32;
    uint8_t data[];
} tFlashHeader;
#endif
#endif // FLASHLOADER_H
