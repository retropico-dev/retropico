//
// Created by cpasjuste on 26/02/24.
//

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include "platform.h"
#include "retropico_config.h"
#include "../bootloader/bootloader.h"

// the file older versions used. It is still the one used on Linux, where the flash is a file system only.
#define RETROPICO_CFG_PATH "flash:/config.bin"

using namespace p2d;
using namespace retropico;

#ifdef PICO_BUILD
#define SETTINGS_SECTOR_TAG 0x31535052u     // "RPS1"

// start of the settings sector (the rest is unused). It is not a file: one in the middle of "flash:" leaves
// no contiguous room for the biggest games.
struct SettingsHeader {
    uint32_t tag;
    uint32_t size;      // of the data that follows: an older, shorter one lacks the last fields
};
#endif

Config::Config() {
    Data data{};
    int32_t len = 0;
#ifdef PICO_BUILD
    const auto *sector = reinterpret_cast<const uint8_t *>(XIP_BASE + FLASH_TARGET_OFFSET_SETTINGS);
    SettingsHeader header{};
    memcpy(&header, sector, sizeof(header));
    if (header.tag == SETTINGS_SECTOR_TAG && header.size <= FLASH_SECTOR_SIZE - sizeof(header)) {
        len = (int32_t) std::min<size_t>(header.size, sizeof(Data));
        memcpy(static_cast<void *>(&data), sector + sizeof(header), len);
        load(data, len);
        m_saved = m_data;
        m_dirty = len < (int32_t) sizeof(Data);
        return;
    }
#endif
    // Linux, or the first start of this version: the settings of the previous one
    Io::init();
    if (!Io::fileExists(RETROPICO_CFG_PATH)) {
        printf("Config::Config: no settings saved, using defaults...\r\n");
        return;
    }
    {
        Io::File file{RETROPICO_CFG_PATH};
        if (!file.isOpen()) return;
        len = file.read(0, (uint32_t) std::min<size_t>(file.getLength(), sizeof(Data)),
                        reinterpret_cast<char *>(&data));
    }
    load(data, len);
#ifdef PICO_BUILD
    if (save()) Io::remove(RETROPICO_CFG_PATH);
#else
    m_saved = m_data;
    m_dirty = len < (int32_t) sizeof(Data);
#endif
}

// an older (shorter) version's data: the fields it lacks keep their defaults
void Config::load(const Data &data, int32_t len) {
    if (len < 6) {
        printf("Config::load: short or unreadable settings, using defaults\r\n");
        return;
    }
    // out of range values (corrupt file): keep the defaults for those
    if (data.volume <= 100) m_data.volume = data.volume;
    if (data.brightness <= 100) m_data.brightness = data.brightness;
    m_data.filer_current_core = data.filer_current_core;   // checked by the ui (menu)
    m_data.filer_current_core_index = data.filer_current_core_index;
    m_data.new_game = data.new_game == 1;
    // fields past len: data still has their defaults
    m_data.auto_load_state = data.auto_load_state != 0;
    m_data.frameskip = data.frameskip != 0;
    m_data.show_fps = data.show_fps != 0;
    m_data.neo_mode = data.neo_mode != 0;
    m_data.lynx_tall = data.lynx_tall == 1;
    m_data.snes_wide = data.snes_wide == 1;
    m_data.state_slot = data.state_slot < 4 ? data.state_slot : 0;
    memcpy(m_data.arcade_filter, data.arcade_filter, sizeof(m_data.arcade_filter));     // checked by the ui (filer)
    printf("Config::Config: volume %i, core %i, index %i\r\n", m_data.volume,
           m_data.filer_current_core, m_data.filer_current_core_index);
}

bool Config::save() {
    // don't rewrite (erase/program) the flash when nothing changed
    if (!m_dirty && memcmp(&m_saved, &m_data, sizeof(Data)) == 0) return true;
#ifdef PICO_BUILD
    // a whole flash sector, only while saving: too big for the stack, and some cores have no 4 KB to spare
    auto *sector = static_cast<uint8_t *>(calloc(1, FLASH_SECTOR_SIZE));
    if (!sector) {
        printf("Config::save: ERROR - out of memory\r\n");
        return false;
    }
    const SettingsHeader header{SETTINGS_SECTOR_TAG, sizeof(Data)};
    memcpy(sector, &header, sizeof(header));
    memcpy(sector + sizeof(header), &m_data, sizeof(Data));
    io_flash_write_sector(FLASH_TARGET_OFFSET_SETTINGS, sector);
    const bool ok = memcmp(sector, reinterpret_cast<const void *>(XIP_BASE + FLASH_TARGET_OFFSET_SETTINGS),
                           FLASH_SECTOR_SIZE) == 0;
    free(sector);
    if (!ok) {
        printf("Config::save: ERROR - could not write the settings sector\r\n");
        return false;
    }
#else
    Io::File file{RETROPICO_CFG_PATH, Io::File::OpenMode::Write};
    if (!file.isOpen()) {
        printf("Config::save: ERROR - could not open file for writing (%s)\r\n", RETROPICO_CFG_PATH);
        return false;
    }
    if (file.write(0, sizeof(Data), reinterpret_cast<const char *>(&m_data)) != sizeof(Data)) {
        printf("Config::save: ERROR - could not write to config file (%s)\r\n", RETROPICO_CFG_PATH);
        return false;
    }
#endif
    m_saved = m_data;
    m_dirty = false;
    printf("Config::save: settings saved\r\n");
    return true;
}
