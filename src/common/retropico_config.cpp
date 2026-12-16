//
// Created by cpasjuste on 26/02/24.
//

#include "retropico_config.h"

#define RETROPICO_CFG_PATH "flash:/config.bin"

using namespace p2d;
using namespace retropico;

Config::Config() {
    Io::init();

    if (Io::fileExists(RETROPICO_CFG_PATH)) {
        Io::File file{RETROPICO_CFG_PATH};
        if (file.isOpen()) {
            printf("Config::Config: reading %s\r\n", RETROPICO_CFG_PATH);
            Data data{};
            if (file.read(0, sizeof(Data), reinterpret_cast<char *>(&data)) == sizeof(Data)) {
                // out of range values (corrupt file): keep the defaults for those
                if (data.volume <= 100) m_data.volume = data.volume;
                if (data.brightness <= 100) m_data.brightness = data.brightness;
                m_data.filer_current_core = data.filer_current_core;   // checked by the ui (menu)
                m_data.filer_current_core_index = data.filer_current_core_index;
                m_data.new_game = data.new_game == 1;
                m_saved = m_data;
            } else {
                printf("Config::Config: short or unreadable config file, using defaults\r\n");
                m_saved.volume = 0xFF;  // never a valid value: the next save() rewrites the file
            }
            printf("Config::Config: volume: %i\r\n", m_data.volume);
            printf("Config::Config: brightness: %i\r\n", m_data.brightness);
            printf("Config::Config: current filer core: %i\r\n", m_data.filer_current_core);
            printf("Config::Config: current filer core index: %i\r\n", m_data.filer_current_core_index);
        }
    } else {
        printf("Config::Config: config file not found, using defaults... (%s)\r\n", RETROPICO_CFG_PATH);
    }
}

bool Config::save() {
    // the file lives in flash: don't rewrite (erase/program) it when nothing changed
    if (m_saved.volume == m_data.volume && m_saved.brightness == m_data.brightness
        && m_saved.filer_current_core == m_data.filer_current_core
        && m_saved.filer_current_core_index == m_data.filer_current_core_index
        && m_saved.new_game == m_data.new_game
        && Io::fileExists(RETROPICO_CFG_PATH)) {
        return true;
    }

    Io::File file{RETROPICO_CFG_PATH, Io::File::OpenMode::Write};
    if (!file.isOpen()) {
        printf("Config::save: ERROR - could not open file for writing (%s)\r\n", RETROPICO_CFG_PATH);
        return false;
    }

    int32_t len = file.write(0, sizeof(Data), reinterpret_cast<const char *>(&m_data));
    if (len != sizeof(Data)) {
        printf("Config::save: ERROR - could not write to config file (%s)\r\n", RETROPICO_CFG_PATH);
        return false;
    }

    m_saved = m_data;
    printf("Config::save: config saved successfully to %s\r\n", RETROPICO_CFG_PATH);

    return true;
}
