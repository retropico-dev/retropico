//
// Created by cpasjuste on 26/02/24.
//

#ifndef RETROPICO_CONFIG_H
#define RETROPICO_CONFIG_H

#include <cstdint>
#include <cstring>
#include <string>
#include <io.h>

#define LIST_BUFFER_MAX 6

namespace retropico {
    class Config {
    public:
        Config();

        bool save();

        uint8_t getVolume() { return m_data.volume; }

        void setVolume(uint8_t volume) { m_data.volume = volume; }

        uint8_t getBrightness() { return m_data.brightness; }

        void setBrightness(uint8_t brightness) { m_data.brightness = brightness; }

        uint8_t getFilerCurrentCore() { return m_data.filer_current_core; }

        void setFilerCurrentCores(uint8_t core) { m_data.filer_current_core = core; }

        uint16_t getFilerCurrentCoreIndex() { return m_data.filer_current_core_index; }

        void setFilerCurrentCoreIndex(uint16_t index) { m_data.filer_current_core_index = index; }

        // launch a new game: the core does not resume the saved state (set by the ui, cleared by the core)
        bool getNewGame() { return m_data.new_game != 0; }

        void setNewGame(bool newGame) { m_data.new_game = newGame ? 1 : 0; }

        // A in the game list resumes the game's saved state (START always starts a new game)
        bool getAutoLoadState() { return m_data.auto_load_state != 0; }

        void setAutoLoadState(bool on) { m_data.auto_load_state = on ? 1 : 0; }

        // cores skip drawing frames when emulation falls behind real time
        bool getFrameskip() { return m_data.frameskip != 0; }

        void setFrameskip(bool on) { m_data.frameskip = on ? 1 : 0; }

        // fps counter in game
        bool getShowFps() { return m_data.show_fps != 0; }

        void setShowFps(bool on) { m_data.show_fps = on ? 1 : 0; }

        // Neo Geo: 0 = arcade (MVS, free play), 1 = console (AES)
        uint8_t getNeoMode() { return m_data.neo_mode; }

        void setNeoMode(uint8_t mode) { m_data.neo_mode = mode ? 1 : 0; }

        // Lynx on a 240 px wide screen: every line twice (240x204) instead of the right proportions (240x153)
        bool getLynxTall() { return m_data.lynx_tall != 0; }

        void setLynxTall(bool on) { m_data.lynx_tall = on ? 1 : 0; }

        // Super Nintendo on a 320 px wide screen (RP2350): the 256 pixels stretched to the full width
        bool getSnesWide() { return m_data.snes_wide != 0; }

        void setSnesWide(bool on) { m_data.snes_wide = on ? 1 : 0; }

        // in-game save state slot (0 = the automatic one, resumed by A)
        uint8_t getStateSlot() { return m_data.state_slot; }

        void setStateSlot(uint8_t slot) { m_data.state_slot = slot < 4 ? slot : 0; }

        // the arcade games listed: those of one core (its file extension, "neo"), all of them if empty
        std::string getArcadeFilter() { return {m_data.arcade_filter, strnlen(m_data.arcade_filter, 4)}; }

        void setArcadeFilter(const std::string &ext) {
            memset(m_data.arcade_filter, 0, sizeof(m_data.arcade_filter));
            memcpy(m_data.arcade_filter, ext.data(), ext.size() < 4 ? ext.size() : 4);
        }

    private:
        // stored as is, in the flash sector FLASH_TARGET_OFFSET_SETTINGS (bootloader.h; Linux: a file). New fields
        // go at the end (older, shorter data keeps the defaults for them)
        struct Data {
            uint8_t volume = 50;
            uint8_t brightness = 100;
            uint8_t filer_current_core = 0;
            uint8_t new_game = 0;
            uint16_t filer_current_core_index = 0;
            uint8_t auto_load_state = 1;
            uint8_t frameskip = 0;          // off: games that keep up only lose frames to audio jitter
            uint8_t show_fps = 0;
            uint8_t neo_mode = 0;
            uint8_t state_slot = 0;
            char arcade_filter[4] = {};     // arcade games shown: this extension's, all if empty
            uint8_t reserved[4] = {};       // (3 were the SD / CPU clocks, now set in the bootloader)
            uint8_t lynx_tall = 0;
            uint8_t snes_wide = 0;
        };

        void load(const Data &data, int32_t len);

        Data m_data{};
        Data m_saved{};     // what is stored (save() skips unchanged data)
        bool m_dirty = true; // nothing stored, or shorter (older) data: save() writes it
    };
}

#endif //RETROPICO_CONFIG_H
