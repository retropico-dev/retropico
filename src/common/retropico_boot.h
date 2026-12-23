//
// Boot settings: what is needed at power-on, before any file system is mounted. Kept in the
// bootloader's config sector and read through XIP:
// - the core to start, and the name of its game (written by the UI when launching a game)
// - the CPU clock, the SD card and LCD clock caps (written by the bootloader's speed tests), used by
//   libpico2d through its p2d_sys_khz() / p2d_sd_max_mhz() / p2d_lcd_mhz() hooks
//

#ifndef RETROPICO_BOOT_H
#define RETROPICO_BOOT_H

#include <cstdint>
#include <string>

namespace retropico {
    class Boot {
    public:
        // the core to start ("NES", "GB"...), "" if none, and its game
        static std::string getCore();

        static std::string getGame();

        static void setCore(const std::string &magic, const std::string &game);

        // CPU clock in MHz (0: the default) and SD card clock cap in MHz (0: none)
        static uint16_t getCpuMhz();

        static uint8_t getSdMaxMhz();

        // LCD clock cap in MHz (0: the default)
        static uint8_t getLcdMhz();

        static void setLcdMhz(uint8_t mhz);

        static uint32_t defaultLcdMhz();

        static void setCpuMhz(uint16_t mhz);

        static void setSdMaxMhz(uint8_t mhz);

        // the default CPU clock, and the one the chip runs at now (MHz, 0 on Linux)
        static uint32_t defaultCpuMhz();

        static uint32_t currentCpuMhz();

        // for the bootloader, before it creates the platform: clock to use instead of the setting
        // (MHz, 0: none), and more libpico2d boot flags (P2D_BOOT_*)
        static uint32_t cpuOverrideMhz;
        static uint32_t lcdOverrideMhz;     // same for the LCD
        static uint32_t bootFlags;
    };
}

#endif //RETROPICO_BOOT_H
