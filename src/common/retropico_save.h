//
// Battery saves: written while the game runs, and rewritten in place
//
#ifndef RETROPICO_SAVE_H
#define RETROPICO_SAVE_H

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "io.h"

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

        // after the write poll() asked for: a failed one is tried again at the next checks (3 times in
        // all, until the data changes again: each try can stall the game if the card is gone)
        void done(bool ok);

    private:
        static uint32_t hash(const void *data, uint32_t size);

        uint32_t m_saved = 0;
        uint32_t m_last = 0;
        uint32_t m_frames = 0;
        uint32_t m_failed = 0;
        uint32_t m_tries = 0;
    };

    // A big battery save (the Neo Geo's 64 KB), written a block at a time between the frames of the running game: only
    // the blocks changed since they were last written, in place, in a file kept open meanwhile.
    class SaveWriter {
    public:
        static constexpr uint32_t BLOCK = 1024;

        // the data as loaded from its file (which may not exist yet)
        void sync(const void *data, uint32_t size);

        // starts writing (or starts over: what changed meanwhile)
        void start(const std::string &path);

        bool active() const { return m_active; }

        // one step: opens the file, writes the next changed block, or closes the file. True when all is done
        bool step();

        // the last save: false if something could not be written (written again with the next one)
        bool ok() const { return m_ok; }

        uint32_t written() const { return m_written; }

        // stops, closes the file
        void stop();

    private:
        const uint8_t *m_data = nullptr;
        uint32_t m_size = 0;
        std::string m_path;
        std::vector<uint32_t> m_hash;           // per block, as last written
        std::unique_ptr<p2d::Io::File> m_file;
        uint32_t m_block = 0, m_written = 0;
        bool m_active = false, m_ok = true;
    };

    // save states. The core's functions stream them through these callbacks. A state is written to a
    // temporary file first, which then takes its place: a failed save or a power cut keeps the last one.
    typedef int (*StateWrite)(void *ctx, const void *data, uint32_t len);
    typedef int (*StateRead)(void *ctx, void *data, uint32_t len);

    bool saveStateFile(const char *core, const std::string &path, int (*save)(StateWrite, void *));

    // 0: loaded, 1: no such file, or the core's error (-1: a state of another game or version, -2: damaged)
    int loadStateFile(const char *core, const std::string &path, int (*load)(StateRead, void *));

    // writes a save file. An existing file of the same size is rewritten in place (no truncation
    // first): a power cut during the write leaves the old or the new data, never an empty file.
    bool writeSaveFile(const std::string &path, const void *data, uint32_t size);
}

#endif //RETROPICO_SAVE_H
