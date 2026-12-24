//
// The favorite games and the last ones played
//

#include <algorithm>
#include "library.h"
#include "retropico_save.h"
#include "../cores/core.h"

using namespace p2d;
using namespace retropico;

#define FAVORITES_PATH "sd:/saves/favorites.txt"
#define RECENT_PATH "sd:/saves/recent.txt"
#define ROMS_ROOT "sd:/roms/"

static void readList(const std::string &path, std::vector<std::string> &list, size_t max) {
    list.clear();
    if (!Io::fileExists(path)) return;
    const Io::File file(path);
    if (!file.isOpen()) return;
    std::string line;
    char buf[256];
    const uint32_t size = file.getLength();
    const auto add = [&] {
        // edited on a PC: "\r\n" line ends, blank lines
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (!line.empty() && list.size() < max && std::find(list.begin(), list.end(), line) == list.end())
            list.push_back(line);
        line.clear();
    };
    for (uint32_t pos = 0; pos < size;) {
        const int32_t n = file.read(pos, std::min<uint32_t>(sizeof(buf), size - pos), buf);
        if (n <= 0) break;
        for (int32_t i = 0; i < n; i++) {
            if (buf[i] == '\n') add();
            else if (line.size() < 300) line += buf[i];
        }
        pos += n;
    }
    add();
}

static bool writeList(const std::string &path, const std::vector<std::string> &list) {
    std::string text;
    size_t size = 0;
    for (const auto &key: list) size += key.size() + 1;
    text.reserve(size);
    for (const auto &key: list) text += key + "\n";
    if (writeSaveFile(path, text.data(), (uint32_t) text.size())) return true;
    printf("Library: could not write %s\r\n", path.c_str());
    return false;
}

void Library::load() {
    readList(FAVORITES_PATH, m_favorites, MAX_FAVORITES);
    readList(RECENT_PATH, m_recent, MAX_RECENT);
    printf("Library: %u favorites, %u recent games\r\n", (unsigned) m_favorites.size(), (unsigned) m_recent.size());
}

std::string Library::key(int core, const std::string &name) {
    return Core::getRomsPath(core).substr(sizeof(ROMS_ROOT) - 1) + "/" + name;
}

int Library::parse(const std::string &key, std::string *name) {
    const auto slash = key.find('/');
    if (slash == std::string::npos) return -1;
    for (int core = Core::Type::Nes; core <= Core::Type::Arcade; core++) {
        if (!Core::isAvailable(core) || Core::getRomsPath(core) != ROMS_ROOT + key.substr(0, slash)) continue;
        *name = key.substr(slash + 1);
        return core;
    }
    return -1;
}

bool Library::setFavorite(const std::string &key, bool on) {
    const auto it = std::find(m_favorites.begin(), m_favorites.end(), key);
    if ((it != m_favorites.end()) == on) return true;
    if (on) {
        if (m_favorites.size() >= MAX_FAVORITES) return false;
        m_favorites.push_back(key);
        if (writeList(FAVORITES_PATH, m_favorites)) return true;
        m_favorites.pop_back();
    } else {
        const auto index = it - m_favorites.begin();
        m_favorites.erase(it);
        if (writeList(FAVORITES_PATH, m_favorites)) return true;
        m_favorites.insert(m_favorites.begin() + index, key);
    }
    return false;
}

void Library::played(const std::string &key) {
    if (!m_recent.empty() && m_recent[0] == key) return;     // the same game again: nothing to write
    const auto it = std::find(m_recent.begin(), m_recent.end(), key);
    if (it != m_recent.end()) m_recent.erase(it);
    else if (m_recent.size() >= MAX_RECENT) m_recent.pop_back();
    m_recent.insert(m_recent.begin(), key);
    writeList(RECENT_PATH, m_recent);
}
