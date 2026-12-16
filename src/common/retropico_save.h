//
// Battery saves: written while the game runs, and rewritten in place
//
#ifndef RETROPICO_SAVE_H
#define RETROPICO_SAVE_H

#include <cstdint>
#include <string>

namespace retropico {
    // Battery saves are written while the game runs too, not only when quitting (a handheld gets
    // switched off): poll() hashes the save data every two seconds and asks for a write once it has
    // changed since the last write, then stayed the same between two checks. A game writing its save
    // is caught a few seconds later; RAM that a game keeps changing is not rewritten all the time
    // (quitting still saves it).
    class SaveWatch {
    public:
        // the data as loaded (after the sram and the state): nothing to write
        void sync(const void *data, uint32_t size);

        // once per frame: true when the data should be written now
        bool poll(const void *data, uint32_t size);

    private:
        static uint32_t hash(const void *data, uint32_t size);

        uint32_t m_saved = 0;
        uint32_t m_last = 0;
        uint32_t m_frames = 0;
    };

    // writes a save file. An existing file of the same size is rewritten in place (no truncation
    // first): a power cut during the write leaves the old or the new data, never an empty file.
    bool writeSaveFile(const std::string &path, const void *data, uint32_t size);
}

#endif //RETROPICO_SAVE_H
