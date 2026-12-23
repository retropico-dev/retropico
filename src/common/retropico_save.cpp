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
    m_saved = h;
    return true;
}

bool retropico::writeSaveFile(const std::string &path, const void *data, const uint32_t size) {
    {
        // same size: rewrite in place
        const Io::File file(path, Io::File::OpenMode::Read | Io::File::OpenMode::Write);
        if (file.isOpen() && file.getLength() == size) {
            return file.write(0, size, static_cast<const char *>(data)) == static_cast<int32_t>(size);
        }
    }
    const Io::File file(path, Io::File::OpenMode::Write);
    return file.isOpen() && file.write(0, size, static_cast<const char *>(data)) == static_cast<int32_t>(size);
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
    stop();
    return true;
}
