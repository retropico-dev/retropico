//
// The favorite games and the last ones played, of all systems: two text files on the sd card, a game per
// line as "snes/Game.sfc" (its path in sd:/roms)
//

#ifndef RETROPICO_LIBRARY_H
#define RETROPICO_LIBRARY_H

#include <string>
#include <vector>

namespace retropico {
    class Library {
    public:
        static constexpr size_t MAX_FAVORITES = 200, MAX_RECENT = 20;

        void load();

        // "snes/Game.sfc"
        static std::string key(int core, const std::string &name);

        // the system of a key and its file name, -1: unknown, or not on this chip
        static int parse(const std::string &key, std::string *name);

        [[nodiscard]] const std::vector<std::string> &favorites() const { return m_favorites; }

        // most recent first
        [[nodiscard]] const std::vector<std::string> &recent() const { return m_recent; }

        // false: could not be written, or the list is full (nothing changed)
        bool setFavorite(const std::string &key, bool on);

        // a game was started
        void played(const std::string &key);

    private:
        std::vector<std::string> m_favorites, m_recent;
    };
}

#endif //RETROPICO_LIBRARY_H
