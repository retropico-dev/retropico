//
// Created by cpasjuste on 01/08/23.
//

#include <algorithm>
#include "core.h"
#include "retropico_boot.h"
#include "retropico_osd.h"
#include "retropico_theme.h"

using namespace p2d;
using namespace retropico;

Core::Core(const Display::Settings &displaySettings, const Core::Type &core) : P2DPlatform(displaySettings) {
    p_config = new Config();
    p_audio->setVolume(p_config->getVolume());

    // resume the state saved on exit, if the settings allow it (also when the core is started directly,
    // by the debugger)
    m_resume = p_config->getAutoLoadState();

    // "new game" (START in the ui): this launch does not resume the saved state. Cleared now (before
    // the core runs anything on core 1), so the next launch resumes again.
    if (p_config->getNewGame()) {
        m_resume = false;
        p_config->setNewGame(false);
        p_config->save();
        printf("Core: new game, the saved state is not resumed\r\n");
    }

    m_frameskip = p_config->getFrameskip();
    printf("Core: cpu %lu MHz, frameskip %s\r\n", (unsigned long) Boot::currentCpuMhz(), m_frameskip ? "auto" : "off");

    // add overlay
    p_overlay = new Overlay(p_config, this, Core::getBounds());
    Core::add(p_overlay);
}

bool Core::loop() {
    // update inputs
    Platform::onInput(0);

    // quit (Linux: the window closed)
    if (p_input->getButtons() & Input::Button::QUIT) return false;

    // START + SELECT: the in-game menu
    const uint16_t raw = getInput()->getRawButtons();
    if ((raw & Input::Button::START) && (raw & Input::Button::SELECT)) {
        if (!gameMenu()) return false;
    }

    // fps counter
    Osd::showFps(p_config->getShowFps(), (uint8_t) (getFps() + 0.5f), (uint8_t) (getDrawnFps() + 0.5f));

    // update loop
    onUpdate(m_delta_clock.restart());

    // drawing is handled in emulated cores
    //onDraw();

    return true;
}

// ---------------------------------------------------------------------------------------------------
// In-game menu: the game paused (core 1 stopped after sending its lines), the menu drawn over the
// picture straight to the LCD, redrawn only when something changes.

namespace {
    enum MenuItem { Resume, SaveState, LoadState, AutoLoad, Frameskip, ShowFps, Screen, Volume, Reset, Quit, MenuCount };
}

static const char *menuLabel(int item) {
    switch (item) {
        case Resume: return "RESUME";
        case SaveState: return "SAVE STATE";
        case LoadState: return "LOAD STATE";
        case AutoLoad: return "AUTO LOAD STATE";
        case Frameskip: return "FRAMESKIP";
        case ShowFps: return "SHOW FPS";
        case Screen: return "SCREEN";
        case Volume: return "VOLUME";
        case Reset: return "RESET GAME";
        default: return "QUIT GAME";
    }
}

bool Core::gameMenu() {
    auto display = getDisplay();
    Theme::init(display);
#ifdef PICO_BUILD
    io_flash_core1_pause();     // core 1 sends its queued lines and stops: the LCD is ours
    display->flush();
#endif
    const bool big = Theme::big;
    // the lines of this core
    int items[MenuCount], count = 0;
    for (int i = 0; i < MenuCount; i++) {
        if ((i == Screen && !screenMode()) || (i == Reset && !p_reset)) continue;
        items[count++] = i;
    }
    const int16_t pw = (int16_t) std::min<int>(Theme::W - 16, big ? 220 : 200);
    const int16_t titleH = big ? 26 : 14;
    const int16_t footH = big ? 22 : 14;
    const int16_t rowH = (int16_t) std::min<int>(big ? 16 : 11, (Theme::H - titleH - footH) / count);
    const int16_t ph = (int16_t) (titleH + count * rowH + footH);
    const int16_t px = (int16_t) ((Theme::W - pw) / 2), py = (int16_t) ((Theme::H - ph) / 2);
    int line = 0, slot = p_config->getStateSlot(), batteryLevel = -1;
    std::string status;
    bool done = false, quit = false, redraw = true, firstDraw = true, confirm = false;
    uint16_t old = getInput()->getRawButtons();     // START + SELECT: wait for their release
    Clock repeat;

    const auto value = [&](int item) -> std::string {
        switch (item) {
            case SaveState:
            case LoadState: {
                std::string v = slot ? "SLOT " + std::to_string(slot) : "AUTO";
                if (item == LoadState && !Io::fileExists(getStatePath(slot))) v += " -";
                return v;
            }
            case AutoLoad: return p_config->getAutoLoadState() ? "ON" : "OFF";
            case Frameskip: return m_frameskip ? "AUTO" : "OFF";
            case ShowFps: return p_config->getShowFps() ? "ON" : "OFF";
            case Screen: return screenMode();
            case Volume: return std::to_string(p_audio->getVolume()) + "%";
            default: return "";
        }
    };

    while (!done) {
        if (redraw) {
            if (firstDraw) {
                // a dark frame around the panel, once
                Theme::panel((int16_t) (px - 4), (int16_t) (py - 4), (int16_t) (pw + 8), (int16_t) (ph + 8), Night, Night);
                firstDraw = false;
            }
            Theme::panel(px, py, pw, ph, NeonPink, Panel);
            Theme::textCentered((int16_t) (Theme::W / 2), (int16_t) (py + (big ? 6 : 3)), "PAUSED", NeonYellow, big ? 2 : 1);
            batteryLevel = Theme::batteryLevel();
            if (batteryLevel >= 0)
                Theme::battery((int16_t) (px + pw - 8 - Theme::batteryWidth()), (int16_t) (py + (big ? 9 : 2)), batteryLevel);
            Theme::gradientLine((int16_t) (px + 6), (int16_t) (py + titleH - 3), (int16_t) (pw - 12), NeonPink, NeonCyan);
            for (int i = 0; i < count; i++) {
                const int16_t y = (int16_t) (py + titleH + i * rowH);
                const int16_t ty = (int16_t) (y + (rowH - Theme::CH) / 2);
                const bool sel = i == line;
                if (sel) {
                    display->fillRect((int16_t) (px + 4), y, (int16_t) (pw - 8), (int16_t) (rowH - 1), SelectBg);
                    display->fillRect((int16_t) (px + 4), y, 2, (int16_t) (rowH - 1), NeonCyan);
                }
                Theme::text((int16_t) (px + 12), ty, menuLabel(items[i]), sel ? TextLight : TextDim);
                const std::string v = value(items[i]);
                if (!v.empty()) {
                    const bool arrows = sel;
                    const int16_t rx = (int16_t) (px + pw - 10);
                    if (arrows) {
                        Theme::textRight(rx, ty, ">", NeonPink);
                        Theme::textRight((int16_t) (rx - Theme::CW * 2), ty, v, NeonCyan);
                        Theme::textRight((int16_t) (rx - Theme::CW * 3 - Theme::textWidth(v)), ty, "<", NeonPink);
                    } else {
                        Theme::textRight(rx, ty, v, Theme::blend(NeonCyan, Panel, 100));
                    }
                }
            }
            const int16_t sy = (int16_t) (py + ph - (big ? 15 : 11));
            Theme::textCentered((int16_t) (Theme::W / 2), sy, status.empty() ? "B: BACK TO THE GAME" : status,
                                status.empty() ? TextDim : NeonGreen);
#ifdef PICO_BUILD
            display->flush();
#else
            display->flip();
#endif
            redraw = false;
        }

        sleep(16);
        if (p_battery) p_battery->loop();
        if (Theme::batteryLevel() != batteryLevel) redraw = true;
        p_input->onUpdate();
        const uint16_t raw = p_input->getRawButtons();
        if (raw & Input::Button::QUIT) {
            quit = done = true;
            break;
        }
        uint16_t pressed = raw & ~old;
        // held directions repeat
        if (raw & old & (Input::Button::UP | Input::Button::DOWN | Input::Button::LEFT | Input::Button::RIGHT)) {
            if (repeat.getElapsedTime().asMilliseconds() > 350) {
                pressed |= raw & (Input::Button::UP | Input::Button::DOWN | Input::Button::LEFT | Input::Button::RIGHT);
                repeat.restart();
            }
        } else if (pressed) {
            repeat.restart();
        }
        old = raw;
        if (!pressed) continue;
        redraw = true;
        const int index = items[line];
        // RESET GAME asks to be pressed twice: any other button cancels it
        const bool confirmed = confirm;
        if (confirm) status.clear();
        confirm = false;
        if (pressed & Input::Button::UP) line = (line + count - 1) % count;
        else if (pressed & Input::Button::DOWN) line = (line + 1) % count;
        else if (pressed & (Input::Button::LEFT | Input::Button::RIGHT)) {
            const int dir = pressed & Input::Button::LEFT ? -1 : 1;
            if (index == SaveState || index == LoadState) {
                slot = (slot + dir + 4) % 4;
                p_config->setStateSlot((uint8_t) slot);
            } else if (index == AutoLoad) {
                p_config->setAutoLoadState(!p_config->getAutoLoadState());
            } else if (index == Frameskip) {
                m_frameskip = !m_frameskip;
                p_config->setFrameskip(m_frameskip);
            } else if (index == ShowFps) {
                p_config->setShowFps(!p_config->getShowFps());
            } else if (index == Screen) {
                nextScreenMode();
            } else if (index == Volume) {
                const int v = std::max(0, std::min<int>(p_audio->getVolumeMax(), p_audio->getVolume() + dir * 10));
                p_audio->setVolume((uint8_t) v);
                p_config->setVolume(p_audio->getVolume());
            }
            status.clear();
        } else if (pressed & (Input::Button::B1 | Input::Button::START)) {
            if (index == Resume) {
                done = true;
            } else if (index == Quit) {
                quit = done = true;
            } else if (index == Reset) {
                if (confirmed) {
                    // from power on: the state slots are not touched
                    p_reset();
                    printf("Core: game reset\r\n");
                    done = true;
                } else {
                    status = "PRESS A AGAIN TO RESET";
                    confirm = true;
                }
            } else if (index == SaveState && p_save_state) {
                status = p_save_state(getStatePath(slot)) ? "STATE SAVED" : "COULD NOT SAVE THE STATE";
            } else if (index == LoadState && p_load_state) {
                if (Io::fileExists(getStatePath(slot))) {
                    // back to the game, from the loaded state
                    if (p_load_state(getStatePath(slot))) done = true;
                    else status = "COULD NOT LOAD THE STATE";
                } else {
                    status = "NO STATE IN THIS SLOT";
                }
            } else if (index == AutoLoad) {
                p_config->setAutoLoadState(!p_config->getAutoLoadState());
            } else if (index == Screen) {
                nextScreenMode();
            } else if (index == Frameskip || index == ShowFps) {
                if (index == Frameskip) {
                    m_frameskip = !m_frameskip;
                    p_config->setFrameskip(m_frameskip);
                } else {
                    p_config->setShowFps(!p_config->getShowFps());
                }
            }
        } else if (pressed & Input::Button::B2) {
            done = true;
        }
    }

    // buttons released before the game sees them again
    while (p_input->getRawButtons() && !(p_input->getRawButtons() & Input::Button::QUIT)) {
        sleep(16);
        p_input->onUpdate();
    }
#ifdef PICO_BUILD
    display->clear();           // the next picture redraws everything
    display->flush();
    io_flash_core1_resume();
#endif
    // remember the settings now (a reset or power off would lose them): written only if they changed,
    // after core 1 resumed (the flash write pauses it again by itself)
    p_config->save();
    m_delta_clock.restart();
    return !quit;
}
