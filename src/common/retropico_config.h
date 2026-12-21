//
// Created by cpasjuste on 26/02/24.
//

#ifndef RETROPICO_CONFIG_H
#define RETROPICO_CONFIG_H

#include <cstdint>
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

        // in-game save state slot (0 = the automatic one, resumed by A)
        uint8_t getStateSlot() { return m_data.state_slot; }

        void setStateSlot(uint8_t slot) { m_data.state_slot = slot < 4 ? slot : 0; }

        // boot settings (also mirrored to the bootloader's config sector, see retropico_boot.h):
        // CPU clock in MHz (0 = default) and SD card clock cap in MHz (0 = none)
        uint16_t getCpuMhz() { return m_data.cpu_mhz; }

        void setCpuMhz(uint16_t mhz) { m_data.cpu_mhz = mhz; }

        uint8_t getSdMaxMhz() { return m_data.sd_max_mhz; }

        void setSdMaxMhz(uint8_t mhz) { m_data.sd_max_mhz = mhz; }

    private:
        // the file is this struct: new fields go at the end (an older, shorter file keeps the
        // defaults for them)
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
            uint8_t sd_max_mhz = 0;
            uint16_t cpu_mhz = 0;
            uint8_t reserved[6] = {};
        };

        Data m_data{};
        Data m_saved{};     // what the file holds (save() skips unchanged data)
        bool m_dirty = true; // no file, or a shorter (older) one: save() writes it
    };
}

#endif //RETROPICO_CONFIG_H
