//
// Release region from a rom file name
//
#include <cstring>
#include "retropico_region.h"

using namespace retropico;

// 1: PAL region, 0: NTSC region, -1: not a region
static int region_kind(const std::string &t) {
    static const char *const pal[] = {
        "Europe", "Australia", "New Zealand", "France", "Germany", "Spain", "Italy", "Sweden", "Netherlands",
        "UK", "United Kingdom", "Scandinavia", "Denmark", "Norway", "Finland", "Portugal", "Greece", "Austria",
        "Switzerland", "Belgium", "Poland", "Russia", "PAL",
        // GoodTools
        "E", "F", "G", "S", "I", "A", "Sw", "Nl", "Eu",
    };
    static const char *const ntsc[] = {
        "USA", "Japan", "World", "Korea", "Brazil", "Canada", "Asia", "Taiwan", "Hong Kong", "China", "NTSC",
        // GoodTools
        "U", "J", "W", "K", "B", "JU", "UE", "JE", "JUE", "1", "4",
    };
    for (const char *r: pal) if (t == r) return 1;
    for (const char *r: ntsc) if (t == r) return 0;
    return -1;
}

bool retropico::isPalName(const std::string &name) {
    size_t pos = 0;
    while ((pos = name.find('(', pos)) != std::string::npos) {
        const size_t end = name.find(')', pos);
        if (end == std::string::npos) break;
        // "(Europe, Australia)": the tags are separated by ", "
        const std::string group = name.substr(pos + 1, end - pos - 1);
        pos = end + 1;
        bool regions = !group.empty(), allPal = true;
        size_t s = 0;
        while (regions && s <= group.size()) {
            size_t e = group.find(", ", s);
            if (e == std::string::npos) e = group.size();
            const int kind = region_kind(group.substr(s, e - s));
            if (kind < 0) regions = false;
            else if (kind == 0) allPal = false;
            s = e + 2;
        }
        // the first group made of regions only is the region tag (not "(Rev 1)", "(En,Fr,De)", ...)
        if (regions) return allPal;
    }
    return false;
}
