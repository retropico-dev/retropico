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

        void setSelection(uint8_t index);

        p2d::Bitmap *getIcon(int core);

        p2d::Bitmap *getSettingsIcon() { return p_settings_icon; }

        // menu line <-> core type (the RP2040 has no SNES and ARCADE lines)
        static Core::Type coreForLine(int line);

        static uint8_t lineForCore(int core);

        static std::string nameForCore(int core);

    private:
        std::vector<p2d::Bitmap *> m_icons;     // per line
        p2d::Bitmap *p_settings_icon;
        int m_line_index = 0;
        int m_first_line = 0;
        p2d::Clock m_clock{};

        [[nodiscard]] int lineCount() const { return (int) m_icons.size() + 1; }    // + SETTINGS


        void onDraw(const p2d::Utility::Vec4i &bounds) override;

        void select();
    };
}

#endif //RETROPICO_MENU_H
