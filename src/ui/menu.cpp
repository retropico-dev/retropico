//
// Created by cpasjuste on 04/07/23.
//

#include "main.h"
#include "menu.h"
#include "retropico_colors.h"
#include "retropico_theme.h"

using namespace p2d;
using namespace retropico;

// one line per system, in alphabetical order (no GENESIS, SUPER NES and ARCADE on the RP2040), then SETTINGS
static const struct {
    Core::Type core;
    const char *icon;
    const char *name;
} s_lines[] = {
#if RETROPICO_HAS_ARCADE
    {Core::Arcade, "res:/romfs/arcade.bmp", "ARCADE"},
#endif
    {Core::Lynx, "res:/romfs/lynx.bmp", "ATARI LYNX"},
    {Core::Gb, "res:/romfs/gameboy.bmp", "GAME BOY"},
    {Core::Gg, "res:/romfs/gamegear.bmp", "GAME GEAR"},
#if RETROPICO_HAS_MD
    {Core::Genesis, "res:/romfs/megadrive.bmp", "GENESIS"},
#endif
    {Core::Sms, "res:/romfs/sms.bmp", "MASTER SYSTEM"},
    {Core::Ngp, "res:/romfs/ngp.bmp", "NEOGEO POCKET"},
    {Core::Nes, "res:/romfs/nes.bmp", "NES"},
    {Core::Pce, "res:/romfs/pce.bmp", "PC ENGINE"},
#if RETROPICO_HAS_SNES
    {Core::Snes, "res:/romfs/snes.bmp", "SUPER NES"},
#endif
};
static constexpr int s_count = sizeof(s_lines) / sizeof(s_lines[0]);

Menu::Menu(const Utility::Vec2i &pos, const Utility::Vec2i &size) : Widget(pos, size) {
    for (const auto &line: s_lines) m_icons.push_back(new Bitmap(Io::File(line.icon), {0, 0}));
    p_settings_icon = new Bitmap(Io::File("res:/romfs/settings.bmp"), {0, 0});
    for (auto icon: m_icons) icon->setAlphaEnabled(true);
    p_settings_icon->setAlphaEnabled(true);
}

Core::Type Menu::coreForLine(int line) {
    return s_lines[line >= 0 && line < s_count ? line : 0].core;
}

uint8_t Menu::lineForCore(int core) {
    for (uint8_t i = 0; i < s_count; i++) if (s_lines[i].core == core) return i;
    // not on this chip, or a corrupt config
    return core == Core::Nes ? 0 : lineForCore(Core::Nes);
}

std::string Menu::nameForCore(int core) {
    return s_lines[lineForCore(core)].name;
}

Bitmap *Menu::getIcon(int core) {
    return m_icons[lineForCore(core)];
}

void Menu::open() {
    auto ui = Ui::getInstance();
    m_line_index = ui->getSettings()->isVisible() ? s_count : lineForCore(ui->getFiler()->getCore());
    m_clock.restart();
    setVisibility(Visibility::Visible);
}

void Menu::setSelection(uint8_t index) {
    if (index < s_count) {
        m_line_index = index;
        Ui::getInstance()->getFiler()->setCore(coreForLine(index));
    }
}

void Menu::select() {
    auto ui = Ui::getInstance();
    if (m_line_index >= s_count) {
        ui->showSettings(true);
    } else {
        ui->showSettings(false);
        ui->getFiler()->setCore(coreForLine(m_line_index));
    }
    setVisibility(Visibility::Hidden);
}

bool Menu::onInput(const uint16_t &buttons) {
    if (!isVisible()) return false;

    if (buttons & Input::Button::UP) {
        m_line_index = m_line_index > 0 ? m_line_index - 1 : lineCount() - 1;
        return true;
    }
    if (buttons & Input::Button::DOWN) {
        m_line_index = m_line_index < lineCount() - 1 ? m_line_index + 1 : 0;
        return true;
    }
    if (buttons & (Input::Button::B1 | Input::Button::START | Input::Button::RIGHT)) {
        select();
        return true;
    }
    if (buttons & (Input::Button::B2 | Input::Button::SELECT | Input::Button::LEFT)) {
        setVisibility(Visibility::Hidden);
        return true;
    }
    return true;    // modal
}

void Menu::onDraw(const Utility::Vec4i &bounds) {
    auto d = Platform::instance()->getDisplay();
    const bool big = Theme::big;
    const int16_t rowH = big ? 20 : 18;     // 16 px icons
    // panel: left side, slides in
    const int16_t pw = big ? 170 : (int16_t) (Theme::W - 8);
    const int16_t maxRows = (int16_t) ((bounds.h - 12) / rowH);
    const int rows = std::min(lineCount(), (int) maxRows);
    const int16_t ph = (int16_t) (rows * rowH + 8);
    const int slide = std::min(256, (int) m_clock.getElapsedTime().asMilliseconds() * 256 / 120);
    const int16_t px = (int16_t) (4 - (pw + 8) * (256 - slide) / 256);
    const int16_t py = (int16_t) (bounds.y + (bounds.h - ph) / 2);

    // dim the list behind
    for (int16_t y = bounds.y; y < bounds.y + bounds.h; y += 2) d->drawFastHLine(0, y, Theme::W, Night);
    Theme::panel(px, py, pw, ph, NeonPink);

    // scroll so the selection is visible
    if (m_line_index < m_first_line) m_first_line = m_line_index;
    if (m_line_index >= m_first_line + rows) m_first_line = m_line_index - rows + 1;

    for (int i = 0; i < rows; i++) {
        const int line = m_first_line + i;
        const int16_t y = (int16_t) (py + 4 + i * rowH);
        const bool settings = line >= s_count;
        const bool sel = line == m_line_index;
        if (sel) {
            d->fillRect((int16_t) (px + 2), y, (int16_t) (pw - 4), rowH, SelectBg);
            d->fillRect((int16_t) (px + 2), y, 2, rowH, NeonCyan);
        }
        Bitmap *icon = settings ? p_settings_icon : m_icons[line];
        icon->onDraw({(int16_t) (px + 7), (int16_t) (y + (rowH - 16) / 2), 16, 16});
        const int16_t ty = (int16_t) (y + (rowH - Theme::CH) / 2);
        const std::string name = settings ? "SETTINGS" : s_lines[line].name;
        Theme::text((int16_t) (px + 28), ty, name, sel ? TextLight : TextDim);
        if (!settings && big) {
            const size_t n = Ui::getInstance()->getFiler()->getCount(s_lines[line].core);
            Theme::textRight((int16_t) (px + pw - 6), ty, std::to_string(n), sel ? NeonCyan : Grid);
        }
    }
    // more lines above / below
    if (m_first_line > 0) Theme::textCentered((int16_t) (px + pw / 2), (int16_t) (py - 3), "^", NeonCyan);
    if (m_first_line + rows < lineCount())
        Theme::textCentered((int16_t) (px + pw / 2), (int16_t) (py + ph - 5), "v", NeonCyan);
}
