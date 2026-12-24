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
#define RETROPICO_HAS_ARCADE 0
#else
#define RETROPICO_HAS_ARCADE 1
#endif
        enum Type {
            Nes = 0,
            Gb = 1,
            Sms = 2,
            Gg = 3,
            Genesis = 4,
            Snes = 5,
            Pce = 6,
            Ngp = 7,
            Lynx = 8,
            Arcade = 9          // RP2350 / Linux only: standalone cores (sd:/cores/<ext>.bin)
        };

        // the core is built for this chip
        static bool isAvailable(int core) {
            if (core == Arcade) return RETROPICO_HAS_ARCADE;
            return true;
        }

        explicit Core(const p2d::Display::Settings &displaySettings, const Core::Type &core);

        bool loop() override;

        virtual void close() {
        }

        virtual bool loadRom(const p2d::Io::File &file) { return false; }

        // why loadRom() failed, empty: nothing special to tell
        const std::string &getError() const { return m_error; }

        virtual std::string getSramPath() { return m_sramPath; };

        virtual std::string getSavePath() { return m_savePath; };

        virtual Config *getConfig() { return p_config; }

        virtual Overlay *getOverlay() { return p_overlay; }

        // false for a "new game" launch (START in the ui): don't load the saved state
        [[nodiscard]] bool resumeState() const { return m_resume; }

        // auto frameskip allowed (settings, in-game menu)
        [[nodiscard]] bool frameskip() const { return m_frameskip && !m_menu_wait; }

        // the core's functions behind the in-game menu, called with the game paused (core 1 stopped):
        // the state slots, and the console's reset (battery saves kept)
        typedef bool (*StateFunc)(const std::string &path);
        typedef void (*ResetFunc)();

        void setMenuHandlers(StateFunc save, StateFunc load, ResetFunc reset) {
            p_save_state = save;
            p_load_state = load;
            p_reset = reset;
        }

        // state file of a slot: 0 is the automatic one (saved on exit, resumed by A in the ui)
        std::string getStatePath(int slot) {
            if (!slot) return m_savePath;
            return m_savePath.substr(0, m_savePath.size() - 4) + ".st" + std::to_string(slot);
        }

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
        // cores with several picture sizes: the current one's name for the in-game menu (nullptr: no such
        // line in the menu), and the switch to the next one (the screen is cleared when the menu closes)
        [[nodiscard]] virtual const char *screenMode() const { return nullptr; }

        virtual void nextScreenMode() {}

        // LCD lines of a picture of so many lines: the handhelds' small ones are shown 1.5 times bigger
        [[nodiscard]] virtual int pictureHeight(int lines) const { return lines > 160 ? lines : lines * 3 / 2; }

        // the picture for the save state slots: asked for, false if there can't be one
        bool takeShot();

        // the in-game menu (START + SELECT): false to quit the game
        bool gameMenu();

        Config *p_config;
        Overlay *p_overlay;
        std::string m_romName;
        std::string m_sramPath;
        std::string m_savePath;
        std::string m_error;
        bool m_resume = true;
        bool m_frameskip = true;
        uint8_t m_menu_wait = 0;    // the menu opens in so many frames at most (the slots' picture is taken)
        StateFunc p_save_state = nullptr;
        StateFunc p_load_state = nullptr;
        ResetFunc p_reset = nullptr;
    };
}

#endif //RETROPICO_CORE_H
