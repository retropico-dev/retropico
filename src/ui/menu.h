//
// Created by cpasjuste on 04/07/23.
//
// System menu (SELECT): pick the system whose games the list shows, or the settings
//

#ifndef RETROPICO_MENU_H
#define RETROPICO_MENU_H

#include <vector>
#include "widget.h"
#include "bitmap.h"
#include "../cores/core.h"

namespace retropico {
    class Menu : public p2d::Widget {
    public:
        bool onInput(const uint16_t &buttons) override;

        Menu(const p2d::Utility::Vec2i &pos, const p2d::Utility::Vec2i &size);

        // show the menu, on the current system's line
        void open();

        p2d::Bitmap *getIcon(int core);

        p2d::Bitmap *getSettingsIcon() { return p_settings_icon; }

        // the lists of games of all systems (Filer::Recent, Filer::Favorites)
        p2d::Bitmap *getListIcon(int list) { return p_list_icons[list - 1]; }

        static const char *nameForList(int list);

        // menu line <-> core type (the RP2040 has no ARCADE line)
        static Core::Type coreForLine(int line);

        static uint8_t lineForCore(int core);

        static std::string nameForCore(int core);

        // an arcade core by its games' extension: "neo" -> "NEO GEO"
        static std::string nameForArcade(const std::string &ext);

    private:
        // the lines: the recent and favorite games, the systems, with under ARCADE its cores that have games, then
        // SETTINGS
        struct Line {
            enum Kind : uint8_t { List, System, ArcadeCore, Settings } kind;
            uint8_t index;      // a Filer::List, in s_lines, or in Filer::getArcadeCores()
        };

        std::vector<Line> m_lines;
        std::vector<p2d::Bitmap *> m_icons;     // per system
        p2d::Bitmap *p_settings_icon;
        p2d::Bitmap *p_list_icons[2];
        int m_line_index = 0;
        int m_first_line = 0;
        p2d::Clock m_clock{};

        [[nodiscard]] int lineCount() const { return (int) m_lines.size(); }

        void onDraw(const p2d::Utility::Vec4i &bounds) override;

        void select();
    };
}

#endif //RETROPICO_MENU_H
