//
// Created by cpasjuste on 14/06/23.
//

#ifndef RETROPICO_FILER_H
#define RETROPICO_FILER_H

#include "widget.h"
#include "../cores/core.h"
#include "romlist.h"

#define ROMS_FOLDER_COUNT 10  // one per Core::Type (nes, gb, sms, gg, md, snes, pce, ngp, lynx, arcade)

namespace retropico {
    class Filer : public p2d::Widget {
    public:
        bool onInput(const uint16_t &buttons) override;

        explicit Filer(const p2d::Utility::Vec2i &pos, const p2d::Utility::Vec2i &size);

        void load();

        void setCore(const Core::Type &core);

        Core::Type getCore() { return m_core; }

        [[nodiscard]] size_t getCount(int core) const {
            return core >= 0 && core < ROMS_FOLDER_COUNT ? m_files[core].size() : 0;
        }

        // "12/345" for the footer (empty: no games)
        [[nodiscard]] std::string getPositionText() const;

        [[nodiscard]] bool isDone() const { return m_done; }

    private:
        RomList m_files[ROMS_FOLDER_COUNT];   // sorted, compact (see romlist.h)
        p2d::Platform *p_platform;
        Core::Type m_core = Core::Type::Nes;
        int m_max_lines = 0;
        int m_index = 0;            // selected game
        int m_first = 0;            // first visible line
        p2d::Clock m_select_clock{};   // since the selection changed (name scrolling)
        bool m_done = false;


        void onDraw(const p2d::Utility::Vec4i &bounds) override;

        void setSelection(int index);

        void launch(int index, bool newGame);
    };
}

#endif //RETROPICO_FILER_H
