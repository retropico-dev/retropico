//****************************************************************************
// Copyright 2021 Richard Hulme
//
// SPDX-License-Identifier: BSD-3-Clause
//
// Flashloader for the RP2040 / RP2350
//
// If there is no new application to be flashed (according to the watchdog
// scratch registers), the flashloader will simply transfer control to the
// existing application starting in the erase block following the flashloader.
// This is the normal case.
//
// If the watchdog scratch registers are correctly set, the flashloader will
// replace the existing application with the new one stored in the location
// provided and then reboot the processor.
//
// If the existing application is invalid, the flashloader will check
// each erase block for a valid update image and flash that if successful.
//
// If all else fails (application is invalid and no update image can be found)
// the flashloader will drop back to bootrom bootloader.

#include <string.h>
#include <stdio.h>
#include <pico/stdio.h>
#include <pico/time.h>
#include <hardware/gpio.h>
#include "hardware/regs/addressmap.h"
#ifdef PICO_RP2350
#include "hardware/regs/m33.h"
#else
#include "hardware/regs/m0plus.h"
#endif
#include "hardware/structs/watchdog.h"
#include "hardware/resets.h"
#include "hardware/flash.h"
#include "hardware/watchdog.h"
#include "pico/bootrom.h"
#include "pico/binary_info.h"
#include "bootloader.h"

#include "bootloader_helper.h"

#include "../../external/misc/libpico2d/src/platforms/pico/misc/pinout.h"

bi_decl(bi_program_version_string("1.10"));

#if !PICO_FLASH_SIZE_BYTES
#error PICO_FLASH_SIZE_BYTES not defined!
#endif

//****************************************************************************
// We don't normally want to link against pico_stdlib as that pulls in lots of
// other stuff we don't need here and we end up at just under 8k before we've
// even started.
// Sometimes though it *is* helpful to use pico_stdlib for checking weird
// errors aren't because of some missing initialisation here so uncomment this
// define to make the necessary changes here but don't forget to change the
// start address for the application in the linker script!
//#define USE_PICO_STDLIB

#define bl2crc(x)      (*((uint32_t*)(((uint32_t)(x) + 0xfc))))

// An application image (the ui or a core, in its bank):
// - RP2040: a 256 byte boot2 block (CRC-32 of its first 252 bytes at 0xfc), the vector table after it
// - RP2350: no boot2, the vector table is at the start: initial stack in SRAM, reset handler in the
//   flash the image runs from (base: where it is, or will be, flashed)
#ifdef PICO_RP2350
#define APP_VECTORS 0
static bool app_image_valid(uint32_t image, uint32_t base) {
    const uint32_t *v = (const uint32_t *) image;
    return v[0] >= 0x20000000u && v[0] <= 0x20082000u && v[1] > base && v[1] < XIP_BASE + PICO_FLASH_SIZE_BYTES;
}
#else
#define APP_VECTORS 0x100
static bool app_image_valid(uint32_t image, uint32_t base) {
    (void) base;
    return crc32((const void *) image, 252, 0xffffffff) == bl2crc(image);
}
#endif

// The maximum number of times the flashloader will try to flash an image
// before it gives up and boots in the bootrom bootloader
static const uint32_t sMaxRetries = 3;

//****************************************************************************
// Start the main application if its boot2 image is valid.
// Will not return unless the image is invalid
int startMainApplication() {
    if (app_image_valid(sAppStartOffset, sAppStartOffset)) {
        // Main application appears to be OK so we can map the application's
        // vector table and jump to the start of its code

        // First make sure we don't get retriggered
        // (any of our magics: update request, or a "boot the ui / a core" request)
        const uint32_t s = watchdog_hw->scratch[0];
        if (s == FLASH_MAGIC1 || s == ~FLASH_MAGIC1
            || (s >= FLASH_MAGIC_UI && s <= FLASH_MAGIC_DEBUG) || (~s >= FLASH_MAGIC_UI && ~s <= FLASH_MAGIC_DEBUG)) {
            watchdog_hw->scratch[0] = 0;
        }

        // Hold DMA block in reset again (in case the application doesn't
        // need DMA and doesn't want to waste power)
        reset_block(RESETS_RESET_DMA_BITS);
        printf("BL: jumping to 0x%08lx (sp 0x%08lx, reset 0x%08lx)\r\n", sAppStartOffset,
               ((const uint32_t *) (sAppStartOffset + APP_VECTORS))[0], ((const uint32_t *) (sAppStartOffset + APP_VECTORS))[1]);
#if defined(PICO_DEBUG_UART) || defined(PICO_DEBUG_USB)
        stdio_flush();
        sleep_ms(5);            // let the UART drain before the application re-initialises it
#endif

        asm volatile (
            "mov r0, %[start]\n"
            "ldr r1, =%[vtable]\n"
            "str r0, [r1]\n"
            "ldmia r0, {r0, r1}\n"
            "msr msp, r0\n"
            "bx r1\n"
            :
#ifdef PICO_RP2350
            : [start] "r"(sAppStartOffset + APP_VECTORS), [vtable] "X"(PPB_BASE + M33_VTOR_OFFSET)
#else
            : [start] "r"(sAppStartOffset + APP_VECTORS), [vtable] "X"(PPB_BASE + M0PLUS_VTOR_OFFSET)
#endif
            :
        );
    }

    // We will only return if the main application couldn't be started
    return 0;
}

// check for combo keys
bool check_bootloader_combo() {
    printf("BL: check_bootloader_combo\r\n");

    if (BTN_PIN_DOWN > -1) {
        gpio_set_function(BTN_PIN_DOWN, GPIO_FUNC_SIO);
        gpio_set_dir(BTN_PIN_DOWN, GPIO_IN);
        gpio_pull_up(BTN_PIN_DOWN);
        sleep_ms(10);
        if (!gpio_get(BTN_PIN_DOWN)) {
            printf("BL: down button pressed (reboot bootloader)\r\n");
            reset_usb_boot(0, 0);
            while (true) tight_loop_contents();
        }
    }

    if (BTN_PIN_UP > -1) {
        gpio_set_function(BTN_PIN_UP, GPIO_FUNC_SIO);
        gpio_set_dir(BTN_PIN_UP, GPIO_IN);
        gpio_pull_up(BTN_PIN_UP);
        sleep_ms(10);
        if (!gpio_get(BTN_PIN_UP)) {
            printf("BL: up button pressed (ui)\r\n");
            return true;
        }
    }

    return false;
}

// check "config" set by filer to determine which core to load
uint32_t get_core_offset() {
    uint8_t *data = (uint8_t *) (XIP_BASE + FLASH_TARGET_OFFSET_CONFIG);
    if (memcmp(data, "NES", 3) == 0) {
        return XIP_BASE + (uint32_t) &__NES_START;
    } else if (memcmp(data, "GB", 2) == 0) {
        return XIP_BASE + (uint32_t) &__GB_START;
    } else if (memcmp(data, "SMS", 3) == 0) {
        return XIP_BASE + (uint32_t) &__SMS_START;
    } else if (memcmp(data, "MD", 3) == 0) {
        return XIP_BASE + (uint32_t) &__MD_START;
#if !PICO_RP2040
    } else if (memcmp(data, "SNES", 5) == 0) {
        return XIP_BASE + (uint32_t) &__SNES_START;
#endif
    } else if (memcmp(data, "PCE", 4) == 0) {
        return XIP_BASE + (uint32_t) &__PCE_START;
    } else if (memcmp(data, "NGP", 4) == 0) {
        return XIP_BASE + (uint32_t) &__NGP_START;
    } else if (memcmp(data, "LYNX", 5) == 0) {
        return XIP_BASE + (uint32_t) &__LYNX_START;
#if !PICO_RP2040
    } else if (memcmp(data, "ARCADE", 7) == 0 || memcmp(data, "CPS1", 5) == 0) {
        // the arcade bank: the standalone core the UI wrote for the current game ("CPS1": older config)
        return XIP_BASE + (uint32_t) &__ARCADE_START;
#endif
    }

    return XIP_BASE + (uint32_t) &__UI_START;
}

#if 0
int isRomInFlash() {
    // check for a valid nes rom
    uint8_t *data = (uint8_t *) (XIP_BASE + FLASH_TARGET_OFFSET_ROM_DATA);
    if (memcmp(data, "NES\x1a", 4) == 0) {
        return 1;
    }

    // check for a valid gb rom (checksum)
    uint8_t x = 0;
    uint16_t i;
    for (i = 0x0134; i <= 0x014C; i++) {
        x = x - data[i] - 1;
    }
    if (x == data[0x014D]) {
        return 2;
    }

    // check for a valid sms rom
    // https://www.smspower.org/Development/ROMHeader
    if (memcmp(data + 0x7FF0, "TMR SEGA", 8) == 0
        || memcmp(data + 0x3FF0, "TMR SEGA", 8) == 0
        || memcmp(data + 0x1FF0, "TMR SEGA", 8) == 0) {
        return 3;
    }

    // no valid rom found, load ui
    return 0;
}
#endif

//****************************************************************************
int main(void) {
    const tFlashHeader *header;
    uint32_t eraseLength = 0;

#if defined(GPIO_PIN_PWR_HOLD) && GPIO_PIN_PWR_HOLD > -1
    /* power latch: keep the board powered */
    gpio_init(GPIO_PIN_PWR_HOLD);
    gpio_set_dir(GPIO_PIN_PWR_HOLD, GPIO_OUT);
    gpio_put(GPIO_PIN_PWR_HOLD, true);
#endif

#if defined(PICO_DEBUG_UART) || defined(PICO_DEBUG_USB)
    stdio_init_all();
#endif
    printf("BL: starting...\r\n");

    uint32_t scratch = watchdog_hw->scratch[0];
    uint32_t image = watchdog_hw->scratch[1];

    printf("BL: scratch: 0x%08lx\r\n", scratch);

    // Use xosc, which will give us a speed boost
    initClock();

    // Take DMA block out of reset so we can use it to calculate CRCs
    unreset_block_wait(RESETS_RESET_DMA_BITS);

    // check for combos keys
    if (check_bootloader_combo()) scratch = FLASH_MAGIC_UI;

    // first check for UI magic to not enter a boot loop if rom doesn't work
    if (scratch == FLASH_MAGIC_UI) {
        sAppStartOffset = XIP_BASE + (uint32_t) &__UI_START;
    } else if (scratch == FLASH_MAGIC_DEBUG && image >= XIP_BASE + APP_VECTORS + 0x1000
               && image < XIP_BASE + PICO_FLASH_SIZE_BYTES && ((image - APP_VECTORS) & 0xfff) == 0
               && app_image_valid(image - APP_VECTORS, image - APP_VECTORS)) {
        // a debugger loaded and started this image (debug_entry.S): boot it, not the last game
        sAppStartOffset = image - APP_VECTORS;
        printf("BL: debugger start\r\n");
    } else {
        sAppStartOffset = get_core_offset();
    }

    printf("BL: sAppStartOffset: 0x%08lx\r\n", sAppStartOffset);

    if ((scratch == FLASH_MAGIC1) && ((image & 0xfff) == 0) && (image > sAppStartOffset)) {
        // Invert the magic number (so we know we've been here) and
        // initialise the retry counter
        watchdog_hw->scratch[0] = ~FLASH_MAGIC1;
        watchdog_hw->scratch[2] = 0;
    } else if (scratch == ~FLASH_MAGIC1) {
        watchdog_hw->scratch[2]++;
    } else if (!startMainApplication()) {
        // the selected core's bank is empty or corrupt (not flashed, or a core this chip doesn't
        // have): start the ui rather than falling through to the bootrom
        if (sAppStartOffset != XIP_BASE + (uint32_t) &__UI_START) {
            printf("BL: core image at 0x%08lx is invalid, starting the ui\r\n", sAppStartOffset);
            sAppStartOffset = XIP_BASE + (uint32_t) &__UI_START;
            startMainApplication();
        }
        printf("BL: startMainApplication failed...\r\n");
        // Tried and failed to start the main application so try to find
        // an update image
        image = sAppStartOffset + 0x1000;

        // In case there are any problems during flashing, make it look like
        // an update was requested so that the retry mechanism is correctly
        // initialised.
        watchdog_hw->scratch[0] = ~FLASH_MAGIC1;
        watchdog_hw->scratch[1] = image;
        watchdog_hw->scratch[2] = 0;
    }

    while (image < (XIP_BASE + PICO_FLASH_SIZE_BYTES)) {
        header = (const tFlashHeader *) image;

        if ((header->magic1 == FLASH_MAGIC1) &&
            (header->magic2 == FLASH_MAGIC2) &&
            (crc32(header->data, header->length, 0xffffffff) == header->crc32) &&
            app_image_valid((uint32_t) header->data, sAppStartOffset)) {
            // Round up erase length to next 4k boundary
            eraseLength = (header->length + 4095) & 0xfffff000;

            // Looks like we've found a valid image but only use it if we
            // are sure that it won't get clobbered when we erase the flash
            // before programming.
            if ((sAppStartOffset + eraseLength) < (uint32_t) header)
                break;
            else
                eraseLength = 0;
        }

        image += 0x1000;
    }

    // If we've found a new, valid image, go ahead and flash it!
    if ((eraseLength != 0) && (watchdog_hw->scratch[2] < sMaxRetries)) {
        flashFirmware(header, eraseLength);

        // Reboot into the new image
        watchdog_reboot(0, 0, 50);

        while (true)
            tight_loop_contents();
    }

    // Something's gone wrong.  The main application is corrupt and/or
    // there was a problem with the update image (or it couldn't be found).

    // If we were originally explicitly triggered by a watchdog reset, try
    // to start the normal application since we didn't before
    if ((scratch == FLASH_MAGIC1) || (scratch == ~FLASH_MAGIC1))
        startMainApplication();

    printf("BL: warning: rebooting to bootloader... \r\n");

    // Otherwise go to the bootrom bootloader as a last resort
    reset_usb_boot(0, 0);
}
