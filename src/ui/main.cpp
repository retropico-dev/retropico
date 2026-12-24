//
// Created by cpasjuste on 30/05/23.
//

/**
 * Copyright (C) 2023 by cpasjuste <cpasjuste@gmail.com>
 *
 * Permission to use, copy, modify, and/or distribute this software for any
 * purpose with or without fee is hereby granted.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES WITH
 * REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY
 * AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT,
 * INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM
 * LOSS OF USE, DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR
 * OTHER TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR
 * PERFORMANCE OF THIS SOFTWARE.
 */

#include "main.h"
#include "retropico_colors.h"
#include "retropico_boot.h"
#include "../bootloader/bootloader.h"

using namespace p2d;
using namespace retropico;

// The RP2040 draws the UI at half size, scaled 2x (two full size buffers don't fit its RAM): big
// text, fewer rows. The RP2350 (and Linux) draw at full size: small text, more rows.
#if (defined(PICO_RP2040) && PICO_RP2040) || defined(RETROPICO_UI_HALF)
#define UI_DIV 2
#else
#define UI_DIV 1
#endif

static Display::Settings ds{
    .displaySize = {DISPLAY_WIDTH, DISPLAY_HEIGHT},         // PICO_DISPLAY_WIDTH / HEIGHT (libpico2d)
    .renderSize = {DISPLAY_WIDTH / UI_DIV, DISPLAY_HEIGHT / UI_DIV},
    .renderBounds = {0, 0, DISPLAY_WIDTH, DISPLAY_HEIGHT},
    .bufferingMode = Display::Buffering::Double,
    .format = Display::Format::RGB565
};

static Ui *s_ui = nullptr;

Ui::Ui(Platform *p) : Widget({0, 0}, p->getDisplay()->getSize()) {
    s_ui = this;
    p_platform = p;
    Theme::init(p_platform->getDisplay());

    // config
    p_config = new Config();

    // title screen while the rom lists load
    Clock titleClock;
    showLoading("Starting...", -1);

    // set repeat delay for ui
    p_platform->getInput()->setRepeatDelay(INPUT_DELAY_UI);

    // create needed directories
    printf("Ui::Ui: creating needed directories\r\n");
    if (!Io::directoryExists("flash:/rom/")) Io::create("flash:/rom/");
    for (int core = Core::Type::Nes; core <= Core::Type::Arcade; core++) {
        if (!Core::isAvailable(core)) continue;
        if (!Io::directoryExists(Core::getRomsPath(core))) Io::create(Core::getRomsPath(core));
        if (!Io::directoryExists(Core::getSavesPath(core))) Io::create(Core::getSavesPath(core));
    }

    // the game list, between the header and the footer
    const Utility::Vec4i area = {
        0, Theme::headerH, Theme::W, (int16_t) (Theme::H - Theme::headerH - Theme::footerH)
    };
    p_filer = new Filer({area.x, area.y}, {area.w, area.h});
    Ui::add(p_filer);

    // settings, same place
    p_settings = new Settings({area.x, area.y}, {area.w, area.h});
    p_settings->setVisibility(Visibility::Hidden);
    Ui::add(p_settings);

    // system menu (SELECT), over the list
    p_menu = new Menu({area.x, area.y}, {area.w, area.h});
    p_menu->setVisibility(Visibility::Hidden);
    Ui::add(p_menu);

    // load / cache files
    showLoading("Reading the SD card...", -1);
    p_filer->load();

    // overlay (volume keys)
    p_overlay = new Overlay(p_config, p_platform, Ui::getBounds());
    Ui::add(p_overlay);

    // let the title screen be seen (Linux: RETROPICO_TITLE_MS, to look at it)
#ifdef NDEBUG
    uint32_t titleMs = 1200;
#else
    uint32_t titleMs = 0;
#endif
#ifdef LINUX
    if (getenv("RETROPICO_TITLE_MS")) titleMs = (uint32_t) atoi(getenv("RETROPICO_TITLE_MS"));
#endif
    while (titleClock.getElapsedTime().asMilliseconds() < titleMs) showLoading("Ready", -1);
}

void Ui::showLoading(const std::string &status, int pct) {
    auto display = p_platform->getDisplay();
    display->clear();
    Theme::loadingScreen(m_clock.getElapsedTime().asMilliseconds(), status, pct);
    display->flip();
}

void Ui::showMessage(const std::string &text, uint32_t ms) {
    m_message = text;
    m_message_ms = ms;
    m_message_clock.restart();
    p_platform->onDraw(p_platform->getBounds());
}

void Ui::showSettings(bool show) {
    p_settings->setVisibility(show ? Visibility::Visible : Visibility::Hidden);
    p_filer->setVisibility(show ? Visibility::Hidden : Visibility::Visible);
    if (!show) p_settings->apply();
}

void Ui::onUpdate(Time delta) {
    Widget::onUpdate(delta);

    if (!m_message.empty() && m_message_clock.getElapsedTime().asMilliseconds() > m_message_ms) m_message.clear();

    // handle auto-repeat speed
    uint16_t buttons = p_platform->getInput()->getButtons();

    // no button for 2 s: erase the flash's free space, a block at a time (~0.3 s each), so the next
    // rom copy only has to program it. A button press stops it at once.
    // (the raw state: getButtons() is DELAY between two repeats, even with nothing pressed)
    if (p_platform->getInput()->getRawButtons()) m_idle_clock.restart();
    else if (m_idle_clock.getElapsedTime().asSeconds() > 2) Io::flashIdleErase();
    if (buttons != Input::Button::DELAY) {
        bool changed = (m_buttons_old ^ buttons) != 0;
        m_buttons_old = buttons;
        if (!changed) {
            if (m_repeat_clock.getElapsedTime().asSeconds() > 3) {
                p_platform->getInput()->setRepeatDelay(INPUT_DELAY_UI / 20);
            } else if (m_repeat_clock.getElapsedTime().asSeconds() > 2) {
                p_platform->getInput()->setRepeatDelay(INPUT_DELAY_UI / 8);
            } else if (m_repeat_clock.getElapsedTime().asSeconds() > 1) {
                p_platform->getInput()->setRepeatDelay(INPUT_DELAY_UI / 4);
            }
        } else {
            p_platform->getInput()->setRepeatDelay(INPUT_DELAY_UI);
            m_repeat_clock.restart();
        }
    }
}

bool Ui::onInput(const uint16_t &buttons) {
    if (buttons & Input::Button::QUIT || p_filer->isDone()) return false;

    // a message box: any button closes it
    if (!m_message.empty() && buttons) {
        m_message.clear();
        return true;
    }

    // the system menu is modal
    if (p_menu->isVisible()) return p_menu->onInput(buttons);

    // SELECT: the system menu (from the list or the settings)
    if (buttons & Input::Button::SELECT) {
        p_menu->open();
        return true;
    }

    return p_settings->isVisible() ? p_settings->onInput(buttons) : p_filer->onInput(buttons);
}

void Ui::drawHeader() {
    auto d = p_platform->getDisplay();
    const int16_t h = Theme::headerH;
    // dark band, neon line under it (pink to cyan)
    d->fillRect(0, 0, Theme::W, h, Theme::blend(Night, Panel, 160));
    Theme::gradientLine(0, (int16_t) (h - 2), Theme::W, NeonPink, NeonCyan);
    Theme::gradientLine(0, (int16_t) (h - 1), Theme::W, Theme::blend(Night, NeonPink, 70),
                        Theme::blend(Night, NeonCyan, 70));

    // right: the current system (or SETTINGS), with its icon
    const bool settings = p_settings->isVisible();
    const auto list = p_filer->getList();
    const std::string name = settings ? "SETTINGS"
                             : list != Filer::System ? Menu::nameForList(list)
                             : p_filer->getCore() == Core::Type::Arcade && !p_filer->getArcadeFilter().empty()
                               ? Menu::nameForArcade(p_filer->getArcadeFilter())
                               : Menu::nameForCore(p_filer->getCore());
    const int16_t ty = (int16_t) ((h - 2 - Theme::CH) / 2);
    int16_t right = (int16_t) (Theme::W - Theme::pad);
    // far right: the battery level
    const int level = Theme::batteryLevel();
    if (level >= 0) {
        const bool compact = Theme::W < 280;
        right = (int16_t) (right - Theme::batteryWidth(compact));
        Theme::battery(right, (int16_t) ((h - 2 - Theme::batteryH) / 2), level, compact);
        right = (int16_t) (right - (compact ? 4 : 7));
    }
    int16_t x = (int16_t) (right - Theme::textWidth(name));
    Theme::text(x, ty, name, NeonYellow);
    // big screens: the system icon, and the logo on the left (no room for them on small ones)
    if (Theme::big) {
        auto icon = settings ? p_menu->getSettingsIcon()
                    : list != Filer::System ? p_menu->getListIcon(list) : p_menu->getIcon(p_filer->getCore());
        if (icon) icon->onDraw({(int16_t) (x - 20), (int16_t) ((h - 2 - 16) / 2), 16, 16});
        Theme::logo((int16_t) (Theme::pad + Theme::textWidth("RETROPICO", 2) / 2), (int16_t) ((h - 2 - 16) / 2), 2);
    } else {
        Theme::text(Theme::pad, ty, "RP", NeonPink);
    }
}

void Ui::drawFooter() {
    auto d = p_platform->getDisplay();
    const int16_t y0 = (int16_t) (Theme::H - Theme::footerH);
    d->fillRect(0, y0, Theme::W, Theme::footerH, Theme::blend(Night, Panel, 160));
    d->drawFastHLine(0, y0, Theme::W, Grid);
    const int16_t ty = (int16_t) (y0 + (Theme::footerH - Theme::CH) / 2 + 1);
    int16_t x = Theme::pad;
    std::string right;
    if (p_menu->isVisible()) {
        x = Theme::hint(x, ty, "A", NeonGreen, "OPEN");
        if (Theme::big) Theme::hint(x, ty, "B", NeonPink, "CLOSE");
    } else if (p_settings->isVisible()) {
        x = Theme::hint(x, ty, "<>", NeonCyan, "CHANGE");
        if (Theme::big) Theme::hint(x, ty, "B", NeonPink, "BACK");
    } else {
        x = Theme::hint(x, ty, "A", NeonGreen, "PLAY");
        const bool wide = Theme::W >= 300;
        x = Theme::hint(x, ty, wide ? "START" : "ST", NeonYellow, "NEW");
        if (Theme::big) {
            x = Theme::hint(x, ty, "B", NeonPink, "FAV");
            Theme::hint(x, ty, "SEL", NeonCyan, wide ? "SYSTEMS" : "MENU");
        }
        right = p_filer->getPositionText();
    }
    if (!right.empty()) Theme::textRight((int16_t) (Theme::W - Theme::pad), ty, right, NeonCyan);
}

void Ui::onDraw(const Utility::Vec4i &bounds) {
    p_platform->getDisplay()->fillRect(0, 0, Theme::W, Theme::H, Night);
    drawHeader();
    drawFooter();

    // the screens (list or settings), the system menu, the overlay
    Widget::onDraw(bounds);

    // message box, over everything
    if (!m_message.empty()) {
        const int16_t w = (int16_t) std::min<int>(Theme::W - 16, Theme::textWidth(m_message) + 24);
        const int16_t h = (int16_t) (Theme::CH + (Theme::big ? 20 : 10));
        const int16_t x = (int16_t) ((Theme::W - w) / 2), y = (int16_t) ((Theme::H - h) / 2);
        Theme::panel(x, y, w, h, NeonPink);
        Theme::textClipped((int16_t) (x + 8), (int16_t) (y + (h - Theme::CH) / 2), (int16_t) (w - 16), m_message,
                           TextLight, m_message_clock.getElapsedTime().asMilliseconds());
    }
}

Ui *Ui::getInstance() {
    return s_ui;
}

int main() {
    auto platform = new P2DPlatform(ds);
    auto ui = new Ui(platform);
    platform->add(ui);

    while (platform->loop() && !ui->isDone()) {
    }

    // save...
    ui->getConfig()->save();

    // reboot: the bootloader starts the core of the game just installed (without looking at its menu keys)
    platform->reboot(ui->isDone() ? FLASH_MAGIC_CORE : 0);

    // not really needed...
    delete (ui);
    delete (platform);

    return 0;
}
