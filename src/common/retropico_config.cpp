//
// Created by cpasjuste on 26/02/24.
//

#include <algorithm>
#include <cstring>
#include "retropico_config.h"

#define RETROPICO_CFG_PATH "flash:/config.bin"

using namespace p2d;
using namespace retropico;

Config::Config() {
    Io::init();
    if (!Io::fileExists(RETROPICO_CFG_PATH)) {
        printf("Config::Config: config file not found, using defaults... (%s)\r\n", RETROPICO_CFG_PATH);
        return;
    }
    Io::File file{RETROPICO_CFG_PATH};
    if (!file.isOpen()) return;
    // an older (shorter) file: the fields it lacks keep their defaults
    Data data{};
    const int32_t len = file.read(0, (uint32_t) std::min<size_t>(file.getLength(), sizeof(Data)),
                                  reinterpret_cast<char *>(&data));
    if (len < 6) {
        printf("Config::Config: short or unreadable config file, using defaults\r\n");
        return;
    }
    // out of range values (corrupt file): keep the defaults for those
    if (data.volume <= 100) m_data.volume = data.volume;
    if (data.brightness <= 100) m_data.brightness = data.brightness;
    m_data.filer_current_core = data.filer_current_core;   // checked by the ui (menu)
    m_data.filer_current_core_index = data.filer_current_core_index;
    m_data.new_game = data.new_game == 1;
    if (len >= (int32_t) sizeof(Data)) {
        m_data.auto_load_state = data.auto_load_state != 0;
        m_data.frameskip = data.frameskip != 0;
        m_data.show_fps = data.show_fps != 0;
        m_data.neo_mode = data.neo_mode != 0;
        m_data.state_slot = data.state_slot < 4 ? data.state_slot : 0;
        memcpy(m_data.arcade_filter, data.arcade_filter, sizeof(m_data.arcade_filter));     // checked by the ui (filer)
        m_dirty = false;
    }
    m_saved = m_data;
    printf("Config::Config: volume %i, core %i, index %i\r\n", m_data.volume,
           m_data.filer_current_core, m_data.filer_current_core_index);
}

bool Config::save() {
    // the file lives in flash: don't rewrite (erase/program) it when nothing changed
    if (!m_dirty && memcmp(&m_saved, &m_data, sizeof(Data)) == 0) return true;
    Io::File file{RETROPICO_CFG_PATH, Io::File::OpenMode::Write};
    if (!file.isOpen()) {
        printf("Config::save: ERROR - could not open file for writing (%s)\r\n", RETROPICO_CFG_PATH);
        return false;
    }
    if (file.write(0, sizeof(Data), reinterpret_cast<const char *>(&m_data)) != sizeof(Data)) {
        printf("Config::save: ERROR - could not write to config file (%s)\r\n", RETROPICO_CFG_PATH);
        return false;
    }
    m_saved = m_data;
    m_dirty = false;
    printf("Config::save: config saved to %s\r\n", RETROPICO_CFG_PATH);
    return true;
}
