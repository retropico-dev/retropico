//
// Created by cpasjuste on 04/07/23.
//

#include "main.h"
#include "settings.h"
#include "retropico_boot.h"
#include "retropico_colors.h"
#include "retropico_theme.h"

#ifdef PICO_BUILD
#include "sdcard.h"
#endif

using namespace p2d;
using namespace retropico;

#ifndef P2D_RP2350_SYS_KHZ
#define P2D_RP2350_SYS_KHZ 360000
#endif

// SD clock caps offered (MHz, 0 = none) and tried by the speed test (fastest first)
static const uint8_t s_sd_speeds[] = {0, 50, 40, 33, 25, 20, 15, 12};
static constexpr int s_sd_speed_count = sizeof(s_sd_speeds);

Settings::Settings(const Utility::Vec2i &pos, const Utility::Vec2i &size) : Widget(pos, size) {
    m_items = {Volume, AutoLoad, Frameskip, ShowFps};
#if RETROPICO_HAS_ARCADE
    m_items.push_back(NeoMode);
#endif
#if !defined(PICO_RP2040) || !PICO_RP2040
    m_items.push_back(CpuClock);    // the RP2040 runs at a fixed clock
#endif
    m_items.push_back(SdSpeed);
    m_items.push_back(SdTest);
    m_items.push_back(About);
}

const char *Settings::label(Item item) {
    switch (item) {
        case Volume: return "VOLUME";
        case AutoLoad: return "AUTO LOAD STATE";
        case Frameskip: return "FRAMESKIP";
        case ShowFps: return "SHOW FPS";
        case NeoMode: return "NEO GEO MODE";
        case CpuClock: return "CPU CLOCK";
        case SdSpeed: return "SD CARD SPEED";
        case SdTest: return "TEST SD CARD SPEED";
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
        case CpuClock: return "Next start. Hold LEFT at power on: default";
        case SdSpeed: return "Limit if games fail to load";
        case SdTest: return "Finds the fastest clock without errors";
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
        case CpuClock:
            return cfg->getCpuMhz() ? std::to_string(cfg->getCpuMhz()) + " MHZ"
                                    : "DEFAULT " + std::to_string(P2D_RP2350_SYS_KHZ / 1000);
        case SdSpeed: return cfg->getSdMaxMhz() ? "MAX " + std::to_string(cfg->getSdMaxMhz()) + " MHZ" : "AUTO";
        case SdTest: return m_sd_result.empty() ? "PRESS A" : m_sd_result;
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
        case CpuClock: return "CPU MHZ";
        case SdSpeed: return "SD SPEED";
        case SdTest: return "SD TEST";
        default: return "ABOUT";
    }
}

std::string Settings::shortValue(Item item) {
    auto cfg = Ui::getInstance()->getConfig();
    switch (item) {
        case CpuClock: return cfg->getCpuMhz() ? std::to_string(cfg->getCpuMhz()) : "DEF";
        case SdSpeed: return cfg->getSdMaxMhz() ? std::to_string(cfg->getSdMaxMhz()) : "AUTO";
        case SdTest: return m_sd_result.empty() ? "A" : m_sd_result.substr(0, m_sd_result.find(' '));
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
        case CpuClock: {
            int i = 0;
            while (i < Boot::cpuClockCount && Boot::cpuClocks[i] != cfg->getCpuMhz()) i++;
            i = (i + dir + Boot::cpuClockCount) % Boot::cpuClockCount;
            cfg->setCpuMhz(Boot::cpuClocks[i]);
            m_boot_changed = true;
            break;
        }
        case SdSpeed: {
            int i = 0;
            while (i < s_sd_speed_count && s_sd_speeds[i] != cfg->getSdMaxMhz()) i++;
            i = (i + dir + s_sd_speed_count) % s_sd_speed_count;
            cfg->setSdMaxMhz(s_sd_speeds[i]);
            m_boot_changed = true;
            break;
        }
        default: return;
    }
    m_changed = true;
}

// Read the same 1 MB twice at each clock, fastest first: the first clock without a CRC error or a
// difference becomes the cap.
void Settings::sdTest() {
    auto ui = Ui::getInstance();
    auto cfg = ui->getConfig();
    int best = 0;
#ifdef PICO_BUILD
    static uint8_t buf[2048];
    const uint32_t first = 8192, sectors = 2048;     // 1 MB, 4 MB into the card
    const int steps = s_sd_speed_count - 1;
    for (int s = 1; s < s_sd_speed_count && !best; s++) {
        const int mhz = s_sd_speeds[s];
        io_sdcard_set_max_mhz(0);
        const float real = io_sdcard_set_clock((float) mhz);
        const uint32_t crc0 = io_sdcard_crc_errors();
        uint32_t sum[2] = {0, 0};
        bool failed = false;
        for (int pass = 0; pass < 2 && !failed; pass++) {
            for (uint32_t sec = 0; sec < sectors; sec += sizeof(buf) / 512) {
                if (io_sdcard_read(first + sec, 0, buf, sizeof(buf)) < 0) {
                    failed = true;
                    break;
                }
                for (uint32_t i = 0; i < sizeof(buf); i += 4)
                    sum[pass] = (sum[pass] << 5 | sum[pass] >> 27) ^ *(uint32_t *) (buf + i);
                if ((sec & 255) == 0) {
                    const int pct = ((s - 1) * 200 + pass * 100 + (int) (sec * 100 / sectors)) / (steps * 2);
                    ui->showLoading("Testing the SD card at " + std::to_string((int) (real + 0.5f)) + " MHz...", pct);
                }
            }
        }
        const uint32_t errors = io_sdcard_crc_errors() - crc0;
        printf("Settings: SD test @ %.1f MHz: %s, %lu crc errors, %s\r\n", real, failed ? "read failed" : "read ok",
               (unsigned long) errors, sum[0] == sum[1] ? "same data" : "DIFFERENT DATA");
        if (!failed && !errors && sum[0] == sum[1]) best = mhz;
    }
    if (!best) best = s_sd_speeds[s_sd_speed_count - 1];
    // run at the new cap from now on
    io_sdcard_set_max_mhz((float) best);
    io_sdcard_set_clock(50.0f);
#else
    best = 50;
    ui->showLoading("Testing the SD card...", 100);
#endif
    m_sd_result = std::to_string(best) + " MHZ OK";
    cfg->setSdMaxMhz((uint8_t) (best >= 50 ? 0 : best));
    m_changed = m_boot_changed = true;
    ui->showMessage("SD card: " + std::to_string(best) + " MHz without errors", 4000);
}

void Settings::apply() {
    if (!m_changed) return;
    auto cfg = Ui::getInstance()->getConfig();
    cfg->save();
    if (m_boot_changed) Boot::write(nullptr, cfg);
    m_changed = m_boot_changed = false;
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
        if (m_items[m_index] == SdTest) sdTest();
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
        const bool arrows = item != SdTest && item != About;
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
