//
// Battery saves: written while the game runs, and rewritten in place
//
#include "platform.h"
#include "retropico_save.h"

using namespace p2d;
using namespace retropico;

// 2 seconds at 60 Hz (50 Hz: 2.4 s)
#define SAVE_WATCH_FRAMES 120

uint32_t SaveWatch::hash(const void *data, uint32_t size) {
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
