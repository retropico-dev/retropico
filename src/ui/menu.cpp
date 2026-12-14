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

    auto h = static_cast<int16_t>(Menu::getSize().y / (8 + RETROPICO_HAS_SNES));
    auto line = new MenuLine({0, 0, static_cast<int16_t>(Menu::getSize().x - 1), h},
                             Io::File("res:/romfs/nes.bmp"), "NES");
    line->setColor(Red);
    line->setOutlineColor(Yellow);
    m_lines.emplace_back(line);
    Menu::add(line);

    line = new MenuLine({0, static_cast<int16_t>(h + 1), static_cast<int16_t>(Menu::getSize().x - 1), h},
                        Io::File("res:/romfs/gameboy.bmp"), "GAMEBOY");
    m_lines.emplace_back(line);
    Menu::add(line);

    line = new MenuLine({0, static_cast<int16_t>(h * 2 - 1), static_cast<int16_t>(Menu::getSize().x - 1), h},
                        Io::File("res:/romfs/sms.bmp"), "SMS");
    m_lines.emplace_back(line);
    Menu::add(line);

    line = new MenuLine({0, static_cast<int16_t>(h * 3 - 1), static_cast<int16_t>(Menu::getSize().x - 1), h},
                        Io::File("res:/romfs/gamegear.bmp"), "GAMEGEAR");
    m_lines.emplace_back(line);
    Menu::add(line);

    line = new MenuLine({0, static_cast<int16_t>(h * 4 - 1), static_cast<int16_t>(Menu::getSize().x - 1), h},
                        Io::File("res:/romfs/megadrive.bmp"), "GENESIS");
    m_lines.emplace_back(line);
    Menu::add(line);

#if RETROPICO_HAS_SNES
    line = new MenuLine({0, static_cast<int16_t>(h * 5 - 1), static_cast<int16_t>(Menu::getSize().x - 1), h},
                        Io::File("res:/romfs/snes.bmp"), "SNES");
    m_lines.emplace_back(line);
    Menu::add(line);
#endif

    line = new MenuLine({0, static_cast<int16_t>(h * (5 + RETROPICO_HAS_SNES) - 1),
                         static_cast<int16_t>(Menu::getSize().x - 1), h},
                        Io::File("res:/romfs/pce.bmp"), "PCENGINE");
    m_lines.emplace_back(line);
    Menu::add(line);

    line = new MenuLine({0, static_cast<int16_t>(h * (6 + RETROPICO_HAS_SNES) - 1),
                         static_cast<int16_t>(Menu::getSize().x - 1), h},
                        Io::File("res:/romfs/ngp.bmp"), "NEOGEO POCKET");
    m_lines.emplace_back(line);
    Menu::add(line);

    line = new MenuLine({0, static_cast<int16_t>(h * (7 + RETROPICO_HAS_SNES) - 1),
                         static_cast<int16_t>(Menu::getSize().x - 1), h},
                        Io::File("res:/romfs/lynx.bmp"), "ATARI LYNX");
    m_lines.emplace_back(line);
    Menu::add(line);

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

// menu lines, in order (no SNES line on the RP2040)
static const Core::Type s_line_cores[] = {
    Core::Nes, Core::Gb, Core::Sms, Core::Gg, Core::Genesis,
#if RETROPICO_HAS_SNES
    Core::Snes,
#endif
    Core::Pce, Core::Ngp, Core::Lynx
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

void Menu::refresh() const {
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
