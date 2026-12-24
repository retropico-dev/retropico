//
// retropico's bootloader. At power-on it starts, in this order:
// - its menu, if a direction key is held (menu.cpp). Debug builds with a UART console also take the
//   console's arrow keys, for a second after power-on
// - what a reboot asked for (watchdog scratch 0, bootloader.h): the UI, the current game, the menu...
// - the core of the last game (boot settings, retropico_boot.h)
// - the UI, when there is no such core or its bank holds no valid firmware
// - the chip's USB bootloader (BOOTSEL), when there is no valid UI either
//
// It runs at the chip's stock clock and voltage: whatever overclock the games use, holding a
// direction key at power-on always gets here. Only the speed tests leave it (tests.cpp).
//

#include "platform.h"
#include "retropico_boot.h"
#include "bootloader.h"
#include "menu.h"
#include "tests.h"

#ifdef PICO_BUILD
#include <pico/stdlib.h>
#include <pico/bootrom.h>
#include <hardware/flash.h>
#include <hardware/resets.h>
#include <hardware/structs/scb.h>
#include <hardware/structs/watchdog.h>
#include "pinout.h"
#endif

using namespace p2d;
using namespace retropico;

#ifndef PICO_BUILD

// Linux: the menu alone
int main() {
    const TestState result = Tests::previewState();
    Menu menu(result.kind != TestKind::None ? &result : nullptr);
    menu.run();
    return 0;
}

#else

// A firmware image (the ui or a core, in its bank):
// - RP2040: a 256 byte boot2 block (CRC-32 of its first 252 bytes at 0xfc), the vector table after it
// - RP2350: no boot2, the vector table is at the start: initial stack in SRAM, reset handler in the
//   flash the image runs from
#ifdef PICO_RP2350
#define APP_VECTORS 0

static bool imageValid(uint32_t image) {
    const auto *v = reinterpret_cast<const uint32_t *>(image);
    return v[0] >= 0x20000000u && v[0] <= 0x20082000u && v[1] > image && v[1] < XIP_BASE + PICO_FLASH_SIZE_BYTES;
}
#else
#define APP_VECTORS 0x100

static bool imageValid(uint32_t image) {
    const auto *p = reinterpret_cast<const uint8_t *>(image);
    uint32_t crc = 0xffffffff;
    for (int i = 0; i < 252; i++) {
        crc ^= (uint32_t) p[i] << 24;
        for (int b = 0; b < 8; b++) crc = crc & 0x80000000u ? crc << 1 ^ 0x04c11db7u : crc << 1;
    }
    return crc == *reinterpret_cast<const uint32_t *>(image + 252);
}
#endif

// Start a firmware image, only returns if it is invalid. Straight from the reset state (nothing but
// the console was set up): once the menu ran, reboot instead.
static void startImage(uint32_t image) {
    if (!imageValid(image)) {
        printf("BL: no valid firmware at 0x%08lx\r\n", image);
        return;
    }
    watchdog_hw->scratch[0] = 0;    // the request is done
    const auto *v = reinterpret_cast<const uint32_t *>(image + APP_VECTORS);
    printf("BL: jumping to 0x%08lx (sp 0x%08lx, reset 0x%08lx)\r\n", image, v[0], v[1]);
#ifdef PICO_DEBUG_UART
    stdio_flush();
    sleep_ms(5);                    // let the UART drain before the application re-initialises it
#endif
    reset_block(RESETS_RESET_DMA_BITS);
    scb_hw->vtor = (uint32_t) v;
    asm volatile (
        "msr msp, %[sp]\n"
        "bx %[pc]\n"
        : : [sp] "r"(v[0]), [pc] "r"(v[1])
    );
    __builtin_unreachable();
}

static uint32_t uiImage() { return XIP_BASE + (uint32_t) &__UI_START; }

// the bank of the last game's core, 0 if none
static uint32_t coreImage() {
    static const struct {
        const char *magic;
        void *const *bank;
    } banks[] = {
        {"NES", &__NES_START}, {"GB", &__GB_START}, {"SMS", &__SMS_START},
        {"MD", &__MD_START}, {"SNES", &__SNES_START}, {"PCE", &__PCE_START}, {"NGP", &__NGP_START}, {"LYNX", &__LYNX_START},
#if !PICO_RP2040
        {"ARCADE", &__ARCADE_START},
#endif
    };
    const std::string core = Boot::getCore();
    for (const auto &b: banks) if (core == b.magic) return XIP_BASE + (uint32_t) b.bank;
    return 0;
}

bool retropico::canResume() {
    const uint32_t image = coreImage();
    return image && imageValid(image);
}

// a direction key at power-on opens the menu
static bool menuKeys() {
    constexpr uint16_t keys = Input::Button::UP | Input::Button::DOWN | Input::Button::LEFT | Input::Button::RIGHT;
    PicoInput input;
    sleep_ms(10);                   // pull-ups
#ifdef PICO_DEBUG_UART
    printf("BL: press an arrow key for the menu\r\n");
    constexpr int ms = 1000;
#else
    constexpr int ms = 0;
#endif
    for (int t = 0; t <= ms; t += 5) {
        input.onUpdate();
        if (input.getRawButtons() & keys) return true;
        if (ms) sleep_ms(5);
    }
    return false;
}

int main() {
#if defined(GPIO_PIN_PWR_HOLD) && GPIO_PIN_PWR_HOLD > -1
    // power latch: keep the board powered
    gpio_init(GPIO_PIN_PWR_HOLD);
    gpio_set_dir(GPIO_PIN_PWR_HOLD, GPIO_OUT);
    gpio_put(GPIO_PIN_PWR_HOLD, true);
#endif

#ifdef PICO_DEBUG_UART
    stdio_init_all();
#endif
    printf("BL: starting...\r\n");

    const uint32_t request = watchdog_hw->scratch[0];
    const uint32_t vectors = watchdog_hw->scratch[1];
    printf("BL: request: 0x%08lx\r\n", request);

    uint32_t image = 0;
    if (request == FLASH_MAGIC_TEST) {
        // a step of a speed test to run, or the end of the test: its result, in the menu
        const TestState result = Tests::run();
        Menu(&result).run();
    } else if (request == FLASH_MAGIC_MENU) {
        Menu(nullptr).run();
    } else if (request == FLASH_MAGIC_UI) {
        // not the last game: no boot loop if it doesn't work
    } else if (request == FLASH_MAGIC_DEBUG) {
        // a debugger loaded and started this image (debug_entry.S): boot it, not the last game
        const uint32_t start = vectors - APP_VECTORS;
        if (start >= XIP_BASE + 0x1000 && start < XIP_BASE + PICO_FLASH_SIZE_BYTES && (start & 0xfff) == 0) {
            printf("BL: debugger start\r\n");
            image = start;
        }
    } else {
        if (request != FLASH_MAGIC_CORE && menuKeys()) Menu(nullptr).run();
        image = coreImage();
    }

    if (image) startImage(image);
    startImage(uiImage());

    printf("BL: rebooting to the USB bootloader...\r\n");
    reset_usb_boot(0, 0);
    while (true) tight_loop_contents();
}

#endif
