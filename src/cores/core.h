//
// Created by cpasjuste on 06/06/23.
//

#ifndef RETROPICO_CORE_H
#define RETROPICO_CORE_H

#include <string>
#include "platform.h"
#include "retropico_config.h"
#include "retropico_overlay.h"

namespace retropico {
    class Core : public P2DPlatform {
    public:
#if defined(PICO_RP2040) && PICO_RP2040
#define RETROPICO_HAS_SNES 0
#define RETROPICO_HAS_ARCADE 0
#else
#define RETROPICO_HAS_SNES 1
#define RETROPICO_HAS_ARCADE 1
#endif
        enum Type {
            Nes = 0,
            Gb = 1,
            Sms = 2,
            Gg = 3,
            Genesis = 4,
            Snes = 5,           // RP2350 / Linux only
            Pce = 6,
            Ngp = 7,
            Lynx = 8,
            Arcade = 9          // RP2350 / Linux only: standalone cores (sd:/cores/<ext>.bin)
        };

        explicit Core(const p2d::Display::Settings &displaySettings, const Core::Type &core);

        bool loop() override;

        virtual void close() {
        }

        virtual bool loadRom(const p2d::Io::File &file) { return false; }

        virtual std::string getSramPath() { return m_sramPath; };

        virtual std::string getSavePath() { return m_savePath; };

        virtual Config *getConfig() { return p_config; }

        virtual Overlay *getOverlay() { return p_overlay; }

        // false for a "new game" launch (START in the ui): don't load the saved state
        [[nodiscard]] bool resumeState() const { return m_resume; }

        static std::string getRomsPath(int core) {
            if (core == Nes) {
                return "sd:/roms/nes";
            } else if (core == Gb) {
                return "sd:/roms/gb";
            } else if (core == Sms) {
                return "sd:/roms/sms";
            } else if (core == Gg) {
                return "sd:/roms/gg";
            } else if (core == Snes) {
                return "sd:/roms/snes";
            } else if (core == Pce) {
                return "sd:/roms/pce";
            } else if (core == Ngp) {
                return "sd:/roms/ngp";
            } else if (core == Lynx) {
                return "sd:/roms/lynx";
            } else if (core == Arcade) {
                return "sd:/roms/arcade";
            } else {
                return "sd:/roms/md";
            }
        }

        static std::string getSavesPath(int core) {
            if (core == Nes) {
                return "sd:/saves/nes";
            } else if (core == Gb) {
                return "sd:/saves/gb";
            } else if (core == Sms) {
                return "sd:/saves/sms";
            } else if (core == Gg) {
                return "sd:/saves/gg";
            } else if (core == Snes) {
                return "sd:/saves/snes";
            } else if (core == Pce) {
                return "sd:/saves/pce";
            } else if (core == Ngp) {
                return "sd:/saves/ngp";
            } else if (core == Lynx) {
                return "sd:/saves/lynx";
            } else if (core == Arcade) {
                return "sd:/saves/arcade";
            } else {
                return "sd:/saves/md";
            }
        }

    protected:
        Config *p_config;
        Overlay *p_overlay;
        std::string m_romName;
        std::string m_sramPath;
        std::string m_savePath;
        bool m_resume = true;
    };
}

#endif //RETROPICO_CORE_H
