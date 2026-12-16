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

    private:
        struct Data {
            uint8_t volume = 50;
            uint8_t brightness = 100;
            uint8_t filer_current_core = 0;
            uint8_t new_game = 0;       // was padding (always 0): the file size is unchanged
            uint16_t filer_current_core_index = 0;
        };

        Data m_data{};
        Data m_saved{};     // what the file holds (save() skips unchanged data)
    };
}

#endif //RETROPICO_CONFIG_H
