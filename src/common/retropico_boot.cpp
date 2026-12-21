//
// Boot settings, see retropico_boot.h
//

#include <cstring>
#include "platform.h"
#include "retropico_boot.h"
#include "../bootloader/bootloader.h"

#ifdef PICO_BUILD
#include "hardware/clocks.h"
#endif

using namespace p2d;
using namespace retropico;

#define BOOT_SETTINGS_OFFSET 256        // after the magic string
#define BOOT_SETTINGS_TAG 0x31535052u   // "RPS1"

struct BootSettings {
    uint32_t tag;
    uint16_t cpu_mhz;       // 0: the default
    uint8_t sd_max_mhz;     // 0: no cap
    uint8_t pad;
};

const uint16_t Boot::cpuClocks[] = {0, 252, 300, 324, 360, 384, 396};
const int Boot::cpuClockCount = sizeof(Boot::cpuClocks) / sizeof(Boot::cpuClocks[0]);

#ifdef PICO_BUILD
static const BootSettings *flashSettings() {
    return reinterpret_cast<const BootSettings *>(XIP_BASE + FLASH_TARGET_OFFSET_CONFIG + BOOT_SETTINGS_OFFSET);
}

// libpico2d hooks (weak there), called at power-on
extern "C" uint32_t p2d_sys_khz() {
    const auto s = flashSettings();
    return s->tag == BOOT_SETTINGS_TAG ? s->cpu_mhz * 1000u : 0;
}

extern "C" float p2d_sd_max_mhz() {
    const auto s = flashSettings();
    return s->tag == BOOT_SETTINGS_TAG ? (float) s->sd_max_mhz : 0;
}
#endif

uint32_t Boot::currentCpuMhz() {
#ifdef PICO_BUILD
    return (clock_get_hz(clk_sys) + 500000) / 1000000;
#else
    return 0;
#endif
}

void Boot::write(const char *magic, Config *config) {
#ifdef PICO_BUILD
    // a whole flash sector: static (4 KB would overflow the core 0 stack)
    static uint8_t sector[FLASH_SECTOR_SIZE];
    const auto *flash = reinterpret_cast<const uint8_t *>(XIP_BASE + FLASH_TARGET_OFFSET_CONFIG);
    memset(sector, 0, sizeof(sector));
    if (magic) strncpy(reinterpret_cast<char *>(sector), magic, BOOT_SETTINGS_OFFSET - 1);
    else memcpy(sector, flash, BOOT_SETTINGS_OFFSET);
    BootSettings s{BOOT_SETTINGS_TAG, config->getCpuMhz(), config->getSdMaxMhz(), 0};
    memcpy(sector + BOOT_SETTINGS_OFFSET, &s, sizeof(s));
    if (memcmp(sector, flash, sizeof(sector)) == 0) return;
    io_flash_write_sector(FLASH_TARGET_OFFSET_CONFIG, sector);
#else
    // Linux: the cores are separate programs, nothing reads it
    (void) magic;
    (void) config;
#endif
}
