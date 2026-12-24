//
// Rom list of one directory: compact (one name buffer + an offset per file) and sorted
//

#include <strings.h>
#include <algorithm>
#include <cstring>
#include "io.h"
#include "romlist.h"

using namespace p2d;
using namespace retropico;

static inline bool is_digit(char c) { return c >= '0' && c <= '9'; }

static inline int to_lower(char c) {
    return (c >= 'A' && c <= 'Z') ? c - 'A' + 'a' : static_cast<unsigned char>(c);
}

// end of the name without its extension ("Game.nes" -> "Game"), so a title sorts before its sequels
// ("Game II.nes" would come first otherwise: ' ' < '.')
static const char *name_end(const char *s) {
    const char *dot = strrchr(s, '.');
    return (dot && dot != s) ? dot : s + strlen(s);
}

int RomList::compare(const char *a, const char *b) {
    const char *const a0 = a, *const b0 = b;
    const char *const ae = name_end(a), *const be = name_end(b);
    while (a < ae && b < be) {
        if (is_digit(*a) && is_digit(*b)) {
            // numbers compare by value: skip leading zeros, then the longer one is bigger
            while (a < ae && *a == '0') a++;
            while (b < be && *b == '0') b++;
            const char *na = a, *nb = b;
            while (a < ae && is_digit(*a)) a++;
            while (b < be && is_digit(*b)) b++;
            const long la = a - na, lb = b - nb;
            if (la != lb) return la < lb ? -1 : 1;
            const int c = strncmp(na, nb, static_cast<size_t>(la));
            if (c != 0) return c;
            continue;
        }
        const int ca = to_lower(*a), cb = to_lower(*b);
        if (ca != cb) return ca < cb ? -1 : 1;
        a++;
        b++;
    }
    if (a < ae || b < be) return a < ae ? 1 : -1;
    // equal for the eye ("Game" / "game", "007" / "7", "Game.nes" / "Game.zip"): keep a stable,
    // deterministic order
    return strcmp(a0, b0);
}

void RomList::clear() {
    // release the memory (clear() alone keeps the capacity)
    std::vector<char>().swap(m_names);
    std::vector<uint32_t>().swap(m_offsets);
}

void RomList::add(const char *name) {
    const size_t len = strlen(name);
    m_offsets.push_back(static_cast<uint32_t>(m_names.size()));
    m_names.insert(m_names.end(), name, name + len + 1);
}

void RomList::sort() {
    std::sort(m_offsets.begin(), m_offsets.end(), [this](const uint32_t x, const uint32_t y) {
        return compare(&m_names[x], &m_names[y]) < 0;
    });
}

int RomList::find(const char *name) const {
    const auto it = std::lower_bound(m_offsets.begin(), m_offsets.end(), name, [this](uint32_t o, const char *n) {
        return compare(&m_names[o], n) < 0;
    });
    return it != m_offsets.end() && !strcmp(&m_names[*it], name) ? (int) (it - m_offsets.begin()) : -1;
}

void RomList::load(const std::string &path) {
    clear();
    Io::FatFs::list_files(path, [this](const Io::File::Info &file) {
        if (file.flags & Io::File::Flags::Directory) return;
        // hidden files: ".", "..", macOS "._name" resource forks, ".DS_Store", ...
        if (file.name.empty() || file.name[0] == '.') return;
        // No-Intro BIOS dumps ("[BIOS] SNK NeoGeo Pocket Color ...") are not games
        if (file.name.compare(0, 6, "[BIOS]") == 0) return;
        // Neo Geo: game.nev is game.neo's companion (program and samples, loaded by the core)
        const size_t n = file.name.size();
        if (n > 4 && strcasecmp(file.name.c_str() + n - 4, ".nev") == 0) return;
        add(file.name.c_str());
    });
    // drop the growth slack: the lists of all systems stay in memory
    m_names.shrink_to_fit();
    m_offsets.shrink_to_fit();
    sort();
}
