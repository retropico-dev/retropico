//
// Created by cpasjuste on 14/06/23.
//

#ifndef RETROPICO_FILER_H
#define RETROPICO_FILER_H

#include <vector>
#include "widget.h"
#include "text.h"
#include "../cores/core.h"
#include "romlist.h"

#define ROMS_FOLDER_COUNT 10  // one per Core::Type (nes, gb, sms, gg, md, snes, pce, ngp, lynx, cps1)

namespace retropico {
    class Filer : public p2d::Widget {
    public:
        explicit Filer(const p2d::Utility::Vec2i &pos, const p2d::Utility::Vec2i &size);

        void load();

        void setCore(const Core::Type &core);

        Core::Type getCore() { return m_core; }

        [[nodiscard]] bool isDone() const { return m_done; }

        // true when no system has any rom
        bool isEmpty() const {
            for (const auto &list: m_files) {
                if (!list.empty()) return false;
            }

            return true;
        }

    private:
        RomList m_files[ROMS_FOLDER_COUNT];   // sorted, compact (see romlist.h)
        p2d::Platform *p_platform;
        Core::Type m_core = Core::Type::Nes;
        int m_max_lines = 0;
        int m_line_height = 0;
        int m_file_index = 0;
        int m_highlight_index = 0;
        p2d::Rectangle *p_highlight;
        std::vector<p2d::Text *> p_lines;
        p2d::Text *p_no_rom_text;
        bool m_done = false;

        bool onInput(const uint16_t &buttons) override;

        void refresh();

        void setSelection(int index);
    };
}

#endif //RETROPICO_FILER_H
