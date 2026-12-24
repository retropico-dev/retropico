//
// Created by cpasjuste on 04/07/23.
//

#include "main.h"
#include "menu.h"
#include "retropico_colors.h"
#include "retropico_theme.h"

using namespace p2d;
using namespace retropico;

// one line per system, in alphabetical order (no ARCADE on the RP2040), then SETTINGS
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
    {Core::Genesis, "res:/romfs/megadrive.bmp", "GENESIS"},
    {Core::Sms, "res:/romfs/sms.bmp", "MASTER SYSTEM"},
    {Core::Ngp, "res:/romfs/ngp.bmp", "NEOGEO POCKET"},
    {Core::Nes, "res:/romfs/nes.bmp", "NES"},
    {Core::Pce, "res:/romfs/pce.bmp", "PC ENGINE"},
    {Core::Snes, "res:/romfs/snes.bmp", "SUPER NES"},
};
static constexpr int s_count = sizeof(s_lines) / sizeof(s_lines[0]);

Menu::Menu(const Utility::Vec2i &pos, const Utility::Vec2i &size) : Widget(pos, size) {
    for (const auto &line: s_lines) m_icons.push_back(new Bitmap(Io::File(line.icon), {0, 0}));
    p_settings_icon = new Bitmap(Io::File("res:/romfs/settings.bmp"), {0, 0});
    p_list_icons[0] = new Bitmap(Io::File("res:/romfs/recent.bmp"), {0, 0});
    p_list_icons[1] = new Bitmap(Io::File("res:/romfs/favorites.bmp"), {0, 0});
    for (auto icon: p_list_icons) icon->setAlphaEnabled(true);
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

const char *Menu::nameForList(int list) {
    return list == Filer::Recent ? "RECENT" : "FAVORITES";
}

std::string Menu::nameForArcade(const std::string &ext) {
    static const struct { const char *ext, *name; } names[] = {
        {"cp2", "CAPCOM CPS2"}, {"cps", "CAPCOM CPS1"}, {"kon", "KONAMI"}, {"neo", "NEO GEO"}, {"s16", "SYSTEM 16"}, {"s18", "SYSTEM 18"}, {"tok", "TOKI"},
    };
    for (const auto &n: names) if (ext == n.ext) return n.name;
    // a core this version doesn't know
    std::string name = ext.empty() ? "?" : ext;
    for (auto &c: name) c = (char) toupper((unsigned char) c);
    return name;
}

Bitmap *Menu::getIcon(int core) {
    return m_icons[lineForCore(core)];
}

void Menu::open() {
    auto ui = Ui::getInstance();
    const auto filer = ui->getFiler();
    const auto &cores = filer->getArcadeCores();
    m_lines.clear();
    m_line_index = 0;
    for (const uint8_t list: {Filer::Recent, Filer::Favorites}) {
        if (filer->getList() == list) m_line_index = lineCount();
        m_lines.push_back({Line::List, list});
    }
    for (uint8_t i = 0; i < s_count; i++) {
        const bool current = filer->getList() == Filer::System && s_lines[i].core == filer->getCore();
        if (current) m_line_index = lineCount();
        m_lines.push_back({Line::System, i});
        // one core only: nothing to filter
        if (s_lines[i].core != Core::Arcade || cores.size() < 2) continue;
        for (uint8_t c = 0; c < cores.size(); c++) {
            if (current && cores[c].ext == filer->getArcadeFilter()) m_line_index = lineCount();
            m_lines.push_back({Line::ArcadeCore, c});
        }
    }
    if (ui->getSettings()->isVisible()) m_line_index = lineCount();
    m_lines.push_back({Line::Settings, 0});
    m_clock.restart();
    setVisibility(Visibility::Visible);
}

void Menu::select() {
    auto ui = Ui::getInstance();
    const Line &line = m_lines[m_line_index];
    if (line.kind == Line::Settings) {
        ui->showSettings(true);
    } else if (line.kind == Line::List) {
        ui->showSettings(false);
        ui->getFiler()->setList((Filer::List) line.index);
    } else {
        const auto filer = ui->getFiler();
        const bool arcadeCore = line.kind == Line::ArcadeCore;
        const Core::Type core = arcadeCore ? Core::Arcade : coreForLine(line.index);
        ui->showSettings(false);
        // ARCADE: the games of all its cores
        if (core == Core::Arcade) filer->setArcadeFilter(arcadeCore ? filer->getArcadeCores()[line.index].ext : "");
        filer->setCore(core);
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
        const Line &l = m_lines[line];
        const bool settings = l.kind == Line::Settings, arcadeCore = l.kind == Line::ArcadeCore;
        const bool list = l.kind == Line::List;
        const bool sel = line == m_line_index;
        if (sel) {
            d->fillRect((int16_t) (px + 2), y, (int16_t) (pw - 4), rowH, SelectBg);
            d->fillRect((int16_t) (px + 2), y, 2, rowH, NeonCyan);
        }
        if (!arcadeCore) {
            Bitmap *icon = settings ? p_settings_icon : list ? getListIcon(l.index) : m_icons[l.index];
            icon->onDraw({(int16_t) (px + 7), (int16_t) (y + (rowH - 16) / 2), 16, 16});
        }
        const int16_t ty = (int16_t) (y + (rowH - Theme::CH) / 2);
        const auto filer = Ui::getInstance()->getFiler();
        const std::string name = settings ? "SETTINGS"
                                 : list ? nameForList(l.index)
                                 : arcadeCore ? "- " + nameForArcade(filer->getArcadeCores()[l.index].ext)
                                 : s_lines[l.index].name;
        Theme::text((int16_t) (px + 28), ty, name, sel ? TextLight : TextDim);
        if (!settings && big) {
            const size_t n = list ? filer->getListCount((Filer::List) l.index)
                             : arcadeCore ? filer->getArcadeCores()[l.index].count
                                        : filer->getCount(s_lines[l.index].core);
            Theme::textRight((int16_t) (px + pw - 6), ty, std::to_string(n), sel ? NeonCyan : Grid);
        }
    }
    // more lines above / below
    if (m_first_line > 0) Theme::textCentered((int16_t) (px + pw / 2), (int16_t) (py - 3), "^", NeonCyan);
    if (m_first_line + rows < lineCount())
        Theme::textCentered((int16_t) (px + pw / 2), (int16_t) (py + ph - 5), "v", NeonCyan);
}
