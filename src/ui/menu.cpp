//
// Created by cpasjuste on 04/07/23.
//

#include "main.h"
#include "menu.h"
#include "retropico_colors.h"

using namespace p2d;
using namespace retropico;

Menu::MenuLine::MenuLine(const Utility::Vec4i &bounds, const Io::File &file, const std::string &text)
    : Rectangle(bounds, Display::Color::Transparent) {
    // outline
    MenuLine::setOutlineThickness(1);
    MenuLine::setOutlineColor(Display::Color::Transparent);

    // add icon
    p_bitmap = new Bitmap(file, {2, static_cast<int16_t>(Widget::getSize().y / 2)});
    p_bitmap->setAlphaEnabled(true);
    p_bitmap->setOrigin(Origin::Left);
    MenuLine::add(p_bitmap);

    // add text
    p_text = new Text(static_cast<int16_t>(p_bitmap->getSize().x + 6),
                      static_cast<int16_t>(Widget::getSize().y / 2),
                      static_cast<int16_t>(Widget::getSize().x - p_bitmap->getSize().x - 8),
                      static_cast<int16_t>(Widget::getSize().y / 2),
                      text);
    p_text->setOrigin(Origin::Left);
    p_text->setColor(Yellow);
    MenuLine::add(p_text);
}

Menu::Menu(const Utility::Vec2i &pos, const Utility::Vec2i &size) : Rectangle(pos, size, GrayDark) {
    Menu::setOutlineColor(Red);
    Menu::setOutlineThickness(1);

    // one line per system, in the order of s_line_cores (see below)
    static const struct {
        const char *icon;
        const char *name;
    } s_lines[] = {
        {"res:/romfs/nes.bmp", "NES"},
        {"res:/romfs/gameboy.bmp", "GAMEBOY"},
        {"res:/romfs/sms.bmp", "SMS"},
        {"res:/romfs/gamegear.bmp", "GAMEGEAR"},
        {"res:/romfs/megadrive.bmp", "GENESIS"},
#if RETROPICO_HAS_SNES
        {"res:/romfs/snes.bmp", "SNES"},
#endif
        {"res:/romfs/pce.bmp", "PCENGINE"},
        {"res:/romfs/ngp.bmp", "NEOGEO POCKET"},
        {"res:/romfs/lynx.bmp", "ATARI LYNX"},
#if RETROPICO_HAS_ARCADE
        {"res:/romfs/arcade.bmp", "ARCADE"},
#endif
    };
    const int count = sizeof(s_lines) / sizeof(s_lines[0]);
    // rows fit the 16x16 icons; the menu shows as many as its height allows and scrolls (refresh)
    m_line_height = 18;
    m_visible_lines = Menu::getSize().y / m_line_height;
    if (m_visible_lines < 1) m_visible_lines = 1;
    if (m_visible_lines > count) m_visible_lines = count;
    const auto h = m_line_height;
    for (int i = 0; i < count; i++) {
        auto line = new MenuLine({0, static_cast<int16_t>(h * i), static_cast<int16_t>(Menu::getSize().x - 1), h},
                                 Io::File(s_lines[i].icon), s_lines[i].name);
        if (i >= m_visible_lines) line->setVisibility(Visibility::Hidden);
        if (i == 0) {
            line->setColor(Red);
            line->setOutlineColor(Yellow);
        }
        m_lines.emplace_back(line);
        Menu::add(line);
    }
#warning "TODO: settings"
    /*
    line = new MenuLine({0, (int16_t) (h * 3 - 1), (int16_t) (getSize().x - 1), h},
                        Io::File("res:/romfs/settings.bmp"), "SETTINGS");
    Menu::add(line);
    m_lines.emplace_back(line);
    */
}

void Menu::setSelection(uint8_t index) {
    if (m_lines.size() > index) {
        m_line_index = index;
        refresh();
    }
}

bool Menu::onInput(const uint16_t &buttons) {
    if (!isVisible()) return false;

    if (buttons & Input::Button::UP) {
        m_line_index--;
        if (m_line_index < 0) {
            m_line_index = static_cast<int8_t>(m_lines.size() - 1);
        }
        refresh();
        return true;
    }

    if (buttons & Input::Button::DOWN) {
        m_line_index++;
        if (m_line_index >= m_lines.size()) {
            m_line_index = 0;
        }
        refresh();
        return true;
    }

    if (buttons & Input::Button::B1
        || buttons & Input::Button::B2
        || buttons & Input::Button::RIGHT) {
        setVisibility(Visibility::Hidden);
        return true;
    }

    return Rectangle::onInput(buttons);
}

// menu lines, in order (no SNES and ARCADE lines on the RP2040)
static const Core::Type s_line_cores[] = {
    Core::Nes, Core::Gb, Core::Sms, Core::Gg, Core::Genesis,
#if RETROPICO_HAS_SNES
    Core::Snes,
#endif
    Core::Pce, Core::Ngp, Core::Lynx,
#if RETROPICO_HAS_ARCADE
    Core::Arcade,
#endif
};

Core::Type Menu::coreForLine(int line) {
    const int n = sizeof(s_line_cores) / sizeof(s_line_cores[0]);
    return s_line_cores[line >= 0 && line < n ? line : 0];
}

uint8_t Menu::lineForCore(int core) {
    for (uint8_t i = 0; i < sizeof(s_line_cores) / sizeof(s_line_cores[0]); i++)
        if (s_line_cores[i] == core) return i;
    return 0;
}

void Menu::refresh() {
    // scroll so the selected line is visible
    const int count = static_cast<int>(m_lines.size());
    if (m_line_index < m_first_line) m_first_line = m_line_index;
    if (m_line_index >= m_first_line + m_visible_lines) m_first_line = m_line_index - m_visible_lines + 1;
    if (m_first_line > count - m_visible_lines) m_first_line = count - m_visible_lines;
    if (m_first_line < 0) m_first_line = 0;
    for (int i = 0; i < count; i++) {
        const bool shown = i >= m_first_line && i < m_first_line + m_visible_lines;
        m_lines.at(i)->setVisibility(shown ? Visibility::Visible : Visibility::Hidden);
        if (shown) m_lines.at(i)->setPosition(0, static_cast<int16_t>((i - m_first_line) * m_line_height));
    }

    Ui::getInstance()->getFiler()->setVisibility(Visibility::Visible);
    Ui::getInstance()->getSettings()->setVisibility(Visibility::Hidden);
    Ui::getInstance()->getFiler()->setCore(coreForLine(m_line_index));
    /*
    } else {
        Ui::getInstance()->getFiler()->setVisibility(Visibility::Hidden);
        Ui::getInstance()->getSettings()->setVisibility(Visibility::Visible);
    }
    */

    for (int i = 0; i < m_lines.size(); i++) {
        if (i == m_line_index) {
            m_lines.at(i)->setColor(Red);
            m_lines.at(i)->setOutlineColor(Yellow);
        } else {
            m_lines.at(i)->setColor(Display::Color::Transparent);
            m_lines.at(i)->setOutlineColor(Display::Color::Transparent);
        }
    }
}
