//
// Battery saves: written while the game runs, and rewritten in place
//
#include "platform.h"
#include "retropico_save.h"

using namespace p2d;
using namespace retropico;

// 2 seconds at 60 Hz (50 Hz: 2.4 s)
#define SAVE_WATCH_FRAMES 120

static uint32_t fnv(const void *data, uint32_t size) {
    // FNV-1a over 32-bit words (the save buffers are word aligned), then the remaining bytes
    uint32_t h = 2166136261u;
    auto p = static_cast<const uint8_t *>(data);
    if (!(reinterpret_cast<uintptr_t>(p) & 3)) {
        auto w = reinterpret_cast<const uint32_t *>(p);
        for (uint32_t n = size >> 2; n; n--) h = (h ^ *w++) * 16777619u;
        p = reinterpret_cast<const uint8_t *>(w);
        size &= 3;
    }
    while (size--) h = (h ^ *p++) * 16777619u;
    return h;
}

uint32_t SaveWatch::hash(const void *data, const uint32_t size) { return fnv(data, size); }

void SaveWatch::sync(const void *data, const uint32_t size) {
    m_saved = m_last = data && size ? hash(data, size) : 0;
    m_frames = 0;
}

bool SaveWatch::poll(const void *data, const uint32_t size) {
    if (!data || !size || ++m_frames < SAVE_WATCH_FRAMES) return false;
    m_frames = 0;
    const uint32_t h = hash(data, size);
    if (h == m_saved) {
        m_last = h;
        return false;
    }
    if (h != m_last) {
        // still changing: check again later
        m_last = h;
        return false;
    }
    if (h != m_failed) m_tries = 0;
    m_saved = h;
    return true;
}

void SaveWatch::done(const bool ok) {
    if (ok) {
        m_tries = 0;
        return;
    }
    m_failed = m_saved;
    if (++m_tries < 3) m_saved = ~m_saved;      // not saved: asked again at the next check
}

bool retropico::writeSaveFile(const std::string &path, const void *data, const uint32_t size) {
    {
        // same size: rewrite in place
        Io::File file(path, Io::File::OpenMode::Read | Io::File::OpenMode::Write);
        if (file.isOpen() && file.getLength() == size) {
            const bool ok = file.write(0, size, static_cast<const char *>(data)) == static_cast<int32_t>(size);
            return file.close() && ok;
        }
    }
    Io::File file(path, Io::File::OpenMode::Write);
    const bool ok = file.isOpen() && file.write(0, size, static_cast<const char *>(data)) == static_cast<int32_t>(size);
    return file.close() && ok;
}

namespace {
    struct StateFile {
        Io::File file;
        uint32_t offset;
    };
}

static int stateWrite(void *ctx, const void *data, const uint32_t len) {
    auto *s = static_cast<StateFile *>(ctx);
    if (s->file.write(s->offset, len, static_cast<const char *>(data)) != static_cast<int32_t>(len)) return -1;
    s->offset += len;
    return 0;
}

static int stateRead(void *ctx, void *data, const uint32_t len) {
    auto *s = static_cast<StateFile *>(ctx);
    if (s->file.read(s->offset, len, static_cast<char *>(data)) != static_cast<int32_t>(len)) return -1;
    s->offset += len;
    return 0;
}

bool retropico::saveStateFile(const char *core, const std::string &path, int (*save)(StateWrite, void *)) {
    const std::string tmp = path + ".tmp";
    StateFile s{Io::File(tmp, Io::File::OpenMode::Write), 0};
    bool ok = s.file.isOpen() && save(stateWrite, &s) == 0;
    ok = s.file.close() && ok;
    if (ok) {
        if (Io::fileExists(path)) Io::remove(path);
        ok = Io::rename(tmp, path);
    } else {
        Io::remove(tmp);
    }
    printf("%s: %s %s (%lu bytes)\r\n", core, ok ? "state saved to" : "could not save state", path.c_str(),
           (unsigned long) s.offset);
    return ok;
}

int retropico::loadStateFile(const char *core, const std::string &path, int (*load)(StateRead, void *)) {
    StateFile s{Io::File(path), 0};
    if (!s.file.isOpen()) return 1;     // no state yet
    const int ret = load(stateRead, &s);
    printf("%s: %s %s\r\n", core, ret == 0 ? "state loaded from" : ret == -1
           ? "ignoring state (other rom/version):" : "corrupt state, reset:", path.c_str());
    return ret;
}

void SaveWriter::sync(const void *data, const uint32_t size) {
    stop();
    m_data = static_cast<const uint8_t *>(data);
    m_size = data ? size : 0;
    m_hash.resize((m_size + BLOCK - 1) / BLOCK);
    for (uint32_t b = 0; b < m_hash.size(); b++) m_hash[b] = fnv(m_data + b * BLOCK, std::min(BLOCK, m_size - b * BLOCK));
}

void SaveWriter::start(const std::string &path) {
    if (!m_size) return;
    if (!m_active) {
        m_ok = true;
        m_written = 0;
    }
    m_path = path;
    m_block = 0;
    m_active = true;
}

void SaveWriter::stop() {
    m_file.reset();
    m_active = false;
}

bool SaveWriter::step() {
    if (!m_active) return true;
    if (!m_file) {
        m_file = std::make_unique<Io::File>(m_path, Io::File::OpenMode::Read | Io::File::OpenMode::Write);
        if (m_file->isOpen() && m_file->getLength() == m_size) return false;
        // no file yet (or another size): all at once, this first time
        m_file.reset();
        m_ok = writeSaveFile(m_path, m_data, m_size);
        if (m_ok) {
            sync(m_data, m_size);
            m_written = m_size;
        }
        m_active = false;
        return true;
    }
    // a few blocks are checked per step, one is written
    for (int n = 0; n < 8 && m_block < m_hash.size(); n++) {
        const uint32_t b = m_block++, len = std::min(BLOCK, m_size - b * BLOCK), h = fnv(m_data + b * BLOCK, len);
        if (h == m_hash[b]) continue;
        if (m_file->write(b * BLOCK, len, reinterpret_cast<const char *>(m_data + b * BLOCK)) != static_cast<int32_t>(len)) {
            m_ok = false;
            stop();
            return true;
        }
        m_hash[b] = h;
        m_written += len;
        return false;
    }
    if (m_block < m_hash.size()) return false;
    if (!m_file->close()) {
        // unknown which blocks reached the card: write them all next time
        for (uint32_t b = 0; b < m_hash.size(); b++) m_hash[b] = ~fnv(m_data + b * BLOCK, std::min(BLOCK, m_size - b * BLOCK));
        m_ok = false;
    }
    stop();
    return true;
}
