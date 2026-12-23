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

#define BOOT_SECTOR_TAG 0x32535052u     // "RPS2"

// start of the config sector (the rest is unused)
struct BootSector {
    uint32_t tag;
    char core[12];
    char game[128];
    uint16_t cpu_mhz;       // 0: the default
    uint8_t sd_max_mhz;     // 0: no cap
    uint8_t lcd_mhz;        // 0: the default
};

uint32_t Boot::cpuOverrideMhz = 0;
uint32_t Boot::lcdOverrideMhz = 0;
uint32_t Boot::bootFlags = 0;

#ifdef PICO_BUILD
static BootSector readSector() {
    BootSector s;
    memcpy(&s, reinterpret_cast<const void *>(XIP_BASE + FLASH_TARGET_OFFSET_CONFIG), sizeof(s));
    if (s.tag != BOOT_SECTOR_TAG) memset(&s, 0, sizeof(s));     // never written
    s.tag = BOOT_SECTOR_TAG;
    s.core[sizeof(s.core) - 1] = s.game[sizeof(s.game) - 1] = 0;
    return s;
}

static void writeSector(const BootSector &s) {
    const auto *flash = reinterpret_cast<const uint8_t *>(XIP_BASE + FLASH_TARGET_OFFSET_CONFIG);
    if (memcmp(&s, flash, sizeof(s)) == 0) return;
    // a whole flash sector: static (4 KB would overflow the core 0 stack)
    static uint8_t sector[FLASH_SECTOR_SIZE];
    memset(sector, 0, sizeof(sector));
    memcpy(sector, &s, sizeof(s));
    io_flash_write_sector(FLASH_TARGET_OFFSET_CONFIG, sector);
}

// libpico2d hooks (weak there), called at power-on
extern "C" uint32_t p2d_sys_khz() {
    return (Boot::cpuOverrideMhz ? Boot::cpuOverrideMhz : Boot::getCpuMhz()) * 1000u;
}

extern "C" float p2d_sd_max_mhz() {
    return (float) Boot::getSdMaxMhz();
}

extern "C" float p2d_lcd_mhz() {
    return (float) (Boot::lcdOverrideMhz ? Boot::lcdOverrideMhz : Boot::getLcdMhz());
}

extern "C" uint32_t p2d_boot_flags() {
#ifdef RETROPICO_BOOTLOADER
    // the bootloader handles the power-on keys
    return Boot::bootFlags | P2D_BOOT_NO_KEYS;
#else
    return Boot::bootFlags;
#endif
}
#else
// Linux: the cores are separate programs, only the bootloader's menu preview reads this
static BootSector s_sector{BOOT_SECTOR_TAG, "SNES", "Super Mario World 2 - Yoshi's Island (USA)", 0, 0, 0};

static BootSector readSector() { return s_sector; }

static void writeSector(const BootSector &s) { s_sector = s; }
#endif

std::string Boot::getCore() { return readSector().core; }

std::string Boot::getGame() { return readSector().game; }

void Boot::setCore(const std::string &magic, const std::string &game) {
    auto s = readSector();
    memset(s.core, 0, sizeof(s.core));
    memset(s.game, 0, sizeof(s.game));
    strncpy(s.core, magic.c_str(), sizeof(s.core) - 1);
    strncpy(s.game, game.c_str(), sizeof(s.game) - 1);
    writeSector(s);
}

uint16_t Boot::getCpuMhz() { return readSector().cpu_mhz; }

uint8_t Boot::getSdMaxMhz() { return readSector().sd_max_mhz; }

void Boot::setCpuMhz(uint16_t mhz) {
    auto s = readSector();
    s.cpu_mhz = mhz;
    writeSector(s);
}

void Boot::setSdMaxMhz(uint8_t mhz) {
    auto s = readSector();
    s.sd_max_mhz = mhz;
    writeSector(s);
}

uint8_t Boot::getLcdMhz() { return readSector().lcd_mhz; }

void Boot::setLcdMhz(uint8_t mhz) {
    auto s = readSector();
    s.lcd_mhz = mhz;
    writeSector(s);
}

uint32_t Boot::defaultLcdMhz() { return (uint32_t) P2D_LCD_MHZ; }

uint32_t Boot::defaultCpuMhz() {
#if defined(PICO_RP2040) && PICO_RP2040
    return 280;
#elif defined(P2D_RP2350_SYS_KHZ)
    return P2D_RP2350_SYS_KHZ / 1000;
#else
    return 360;
#endif
}

uint32_t Boot::currentCpuMhz() {
#ifdef PICO_BUILD
    return (clock_get_hz(clk_sys) + 500000) / 1000000;
#else
    return 0;
#endif
}
