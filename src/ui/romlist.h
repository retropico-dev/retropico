//
// Rom list of one directory: compact (one name buffer + an offset per file) and sorted
//

#ifndef RETROPICO_ROMLIST_H
#define RETROPICO_ROMLIST_H

#include <cstdint>
#include <string>
#include <vector>

namespace retropico {
    class RomList {
    public:
        // list the files of a directory (no directories, no hidden "." files), sorted
        void load(const std::string &path);

        // add a name (no sorting: call sort() after adding)
        void add(const char *name);

        // case-insensitive "natural" order: "Mega Man 2" before "Mega Man 10"
        void sort();

        void clear();

        [[nodiscard]] size_t size() const { return m_offsets.size(); }

        [[nodiscard]] bool empty() const { return m_offsets.empty(); }

        [[nodiscard]] const char *name(size_t index) const { return &m_names[m_offsets[index]]; }

        // index of a name in the sorted list, -1: not there
        [[nodiscard]] int find(const char *name) const;

        // natural, case-insensitive compare (< 0, 0, > 0)
        static int compare(const char *a, const char *b);

    private:
        // all names, '\0' separated: no allocation per file (a std::string per rom used ~100 bytes)
        std::vector<char> m_names;
        // start of each name in m_names: sorting moves these, not the names
        std::vector<uint32_t> m_offsets;
    };
}

#endif //RETROPICO_ROMLIST_H
