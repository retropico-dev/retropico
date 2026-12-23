//
// Created by cpasjuste on 04/07/23.
//
// Settings screen: LEFT / RIGHT change a value, A runs an action, B or SELECT leaves (saved then)
//

#ifndef RETROPICO_SETTINGS_H
#define RETROPICO_SETTINGS_H

#include <string>
#include <vector>
#include "widget.h"

namespace retropico {
    class Settings : public p2d::Widget {
    public:
        bool onInput(const uint16_t &buttons) override;

        Settings(const p2d::Utility::Vec2i &pos, const p2d::Utility::Vec2i &size);

        // save the config if anything changed
        void apply();

    private:
        enum Item {
            Volume, AutoLoad, Frameskip, ShowFps, NeoMode, BootMenu, About
        };
        std::vector<Item> m_items;
        int m_index = 0;
        int m_first = 0;
        bool m_changed = false;

        void onDraw(const p2d::Utility::Vec4i &bounds) override;

        void change(Item item, int dir);

        void bootMenu();

        static const char *label(Item item);

        static const char *shortLabel(Item item);

        std::string shortValue(Item item);

        std::string value(Item item);

        static const char *help(Item item);
    };
}

#endif //RETROPICO_SETTINGS_H
