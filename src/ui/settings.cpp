//
// Created by cpasjuste on 04/07/23.
//

#include "main.h"
#include "settings.h"
#include "retropico_boot.h"
#include "retropico_colors.h"
#include "retropico_theme.h"

#include "../bootloader/bootloader.h"

using namespace p2d;
using namespace retropico;

Settings::Settings(const Utility::Vec2i &pos, const Utility::Vec2i &size) : Widget(pos, size) {
    m_items = {Volume, AutoLoad, Frameskip, ShowFps};
#if RETROPICO_HAS_ARCADE
    m_items.push_back(NeoMode);
#endif
#if defined(PICO_USE_BOOTLOADER) || defined(LINUX)
    m_items.push_back(BootMenu);
#endif
    m_items.push_back(About);
}

const char *Settings::label(Item item) {
    switch (item) {
        case Volume: return "VOLUME";
        case AutoLoad: return "AUTO LOAD STATE";
        case Frameskip: return "FRAMESKIP";
        case ShowFps: return "SHOW FPS";
        case NeoMode: return "NEO GEO MODE";
        case BootMenu: return "BOOTLOADER MENU";
        default: return "ABOUT";
    }
}

const char *Settings::help(Item item) {
    switch (item) {
        case Volume: return "Sound volume (also the volume keys)";
        case AutoLoad: return "Continue where you left a game";
        case Frameskip: return "Skip frames when a game runs slow";
        case ShowFps: return "Frames per second, in game";
        case NeoMode: return "Arcade: free play, UniBIOS menus";
        case BootMenu: return "SD speed, overclock, USB drive (reboots)";
        default: return "retropico by cpasjuste";
    }
}

std::string Settings::value(Item item) {
    auto cfg = Ui::getInstance()->getConfig();
    switch (item) {
        case Volume: return std::to_string(cfg->getVolume()) + "%";
        case AutoLoad: return cfg->getAutoLoadState() ? "ON" : "OFF";
        case Frameskip: return cfg->getFrameskip() ? "AUTO" : "OFF";
        case ShowFps: return cfg->getShowFps() ? "ON" : "OFF";
        case NeoMode: return cfg->getNeoMode() ? "CONSOLE" : "ARCADE";
        case BootMenu: return "PRESS A";
        default: {
#if defined(PICO_RP2040) && PICO_RP2040
            std::string chip = "RP2040";
#elif defined(PICO_BUILD)
            std::string chip = "RP2350";
#else
            std::string chip = "LINUX";
#endif
            const auto mhz = Boot::currentCpuMhz();
            return mhz ? chip + " " + std::to_string(mhz) + " MHZ" : chip;
        }
    }
}

// small screens (20 columns): short labels and values
const char *Settings::shortLabel(Item item) {
    switch (item) {
        case Volume: return "VOLUME";
        case AutoLoad: return "AUTO LOAD";
        case Frameskip: return "FRAMESKIP";
        case ShowFps: return "SHOW FPS";
        case NeoMode: return "NEO GEO";
        case BootMenu: return "BOOT MENU";
        default: return "ABOUT";
    }
}

std::string Settings::shortValue(Item item) {
    switch (item) {
        case BootMenu: return "A";
        default: return value(item);
    }
}

void Settings::change(Item item, int dir) {
    auto ui = Ui::getInstance();
    auto cfg = ui->getConfig();
    switch (item) {
        case Volume: {
            auto audio = ui->getPlatform()->getAudio();
            int v = cfg->getVolume() + dir * 10;
            v = v < 0 ? 0 : v > 100 ? 100 : v;
            audio->setVolume(v);
            cfg->setVolume(audio->getVolume());
            break;
        }
        case AutoLoad: cfg->setAutoLoadState(!cfg->getAutoLoadState());
            break;
        case Frameskip: cfg->setFrameskip(!cfg->getFrameskip());
            break;
        case ShowFps: cfg->setShowFps(!cfg->getShowFps());
            break;
        case NeoMode: cfg->setNeoMode(!cfg->getNeoMode());
            break;
        default: return;
    }
    m_changed = true;
}

// reboot into the bootloader's menu (SD card speed, overclock, USB drive...)
void Settings::bootMenu() {
    apply();
    printf("Settings: rebooting to the bootloader menu\r\n");
    Ui::getInstance()->getPlatform()->reboot(FLASH_MAGIC_MENU);
    Ui::getInstance()->showMessage("Only on the device", 2000);     // Linux: no reboot
}

void Settings::apply() {
    if (!m_changed) return;
    auto cfg = Ui::getInstance()->getConfig();
    cfg->save();
    m_changed = false;
}

bool Settings::onInput(const uint16_t &buttons) {
    if (!isVisible()) return false;
    const int count = (int) m_items.size();
    if (buttons & Input::Button::UP) {
        m_index = m_index > 0 ? m_index - 1 : count - 1;
    } else if (buttons & Input::Button::DOWN) {
        m_index = m_index < count - 1 ? m_index + 1 : 0;
    } else if (buttons & (Input::Button::LEFT | Input::Button::RIGHT)) {
        change(m_items[m_index], buttons & Input::Button::LEFT ? -1 : 1);
    } else if (buttons & (Input::Button::B1 | Input::Button::START)) {
        if (m_items[m_index] == BootMenu) bootMenu();
        else change(m_items[m_index], 1);
    } else if (buttons & Input::Button::B2) {
        Ui::getInstance()->showSettings(false);
    }
    return true;
}

void Settings::onDraw(const Utility::Vec4i &bounds) {
    auto d = Platform::instance()->getDisplay();
    const bool big = Theme::big;
    const int16_t rowH = big ? 17 : 11;
    const int16_t helpH = big ? 16 : 0;     // help line of the selected item, at the bottom
    const int16_t x0 = (int16_t) (bounds.x + (big ? 8 : 2)), w = (int16_t) (bounds.w - (big ? 16 : 4));
    const int rows = std::max(1, (bounds.h - helpH - 4) / rowH);
    const int count = (int) m_items.size();
    if (m_index < m_first) m_first = m_index;
    if (m_index >= m_first + rows) m_first = m_index - rows + 1;

    for (int i = 0; i < std::min(rows, count - m_first); i++) {
        const int index = m_first + i;
        const Item item = m_items[index];
        const bool sel = index == m_index;
        const int16_t y = (int16_t) (bounds.y + 4 + i * rowH);
        const int16_t ty = (int16_t) (y + (rowH - Theme::CH) / 2);
        if (sel) {
            d->fillRect(x0, y, w, (int16_t) (rowH - 1), SelectBg);
            d->drawRect(x0, y, w, (int16_t) (rowH - 1), NeonPink);
        } else {
            d->drawFastHLine(x0, (int16_t) (y + rowH - 1), w, RowAlt);
        }
        Theme::text((int16_t) (x0 + 4), ty, big ? label(item) : shortLabel(item), sel ? TextLight : TextDim);
        // value: cyan, with arrows when it can change
        const std::string v = big ? value(item) : shortValue(item);
        const bool arrows = item != BootMenu && item != About;
        const uint16_t vc = item == About ? TextDim : sel ? NeonCyan : Theme::blend(NeonCyan, Night, 90);
        if (item == About && !big) continue;
        if (sel && arrows) {
            Theme::textRight((int16_t) (x0 + w - 4), ty, ">", NeonPink);
            Theme::textRight((int16_t) (x0 + w - 4 - Theme::CW * 2), ty, v, vc);
            Theme::textRight((int16_t) (x0 + w - 4 - Theme::CW * 3 - Theme::textWidth(v)), ty, "<", NeonPink);
        } else {
            Theme::textRight((int16_t) (x0 + w - 4), ty, v, vc);
        }
    }

    // help line
    if (helpH) {
        const int16_t hy = (int16_t) (bounds.y + bounds.h - helpH + (helpH - Theme::CH) / 2);
        d->drawFastHLine(x0, (int16_t) (bounds.y + bounds.h - helpH - 1), w, Grid);
        Theme::textCentered((int16_t) (Theme::W / 2), hy, help(m_items[m_index]), NeonYellow);
    }

    Widget::onDraw(bounds);
}
