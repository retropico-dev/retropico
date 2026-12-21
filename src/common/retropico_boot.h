//
// Boot settings: what libpico2d needs at power-on, before any file system is mounted (CPU clock, SD
// card clock cap). Kept in the bootloader's config sector (which also holds the core to start), at
// BOOT_SETTINGS_OFFSET, and read through XIP by p2d_sys_khz() / p2d_sd_max_mhz() (libpico2d hooks).
//

#ifndef RETROPICO_BOOT_H
#define RETROPICO_BOOT_H

#include <cstdint>
#include "retropico_config.h"

namespace retropico {
    class Boot {
    public:
        // write the config sector: the core to start (magic: "NES", "GB"... or nullptr to keep the
        // one in flash) and the boot settings from config. Skipped when the sector already matches.
        static void write(const char *magic, Config *config);

        // CPU clocks offered by the settings (MHz, 0 = the default), RP2350 only
        static const uint16_t cpuClocks[];
        static const int cpuClockCount;

        // the clock the chip runs at now (MHz)
        static uint32_t currentCpuMhz();
    };
}

#endif //RETROPICO_BOOT_H
