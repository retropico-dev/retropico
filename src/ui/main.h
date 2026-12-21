//
// Created by cpasjuste on 06/02/24.
//

#ifndef RETROPICO_MAIN_H
#define RETROPICO_MAIN_H

#include "retropico_config.h"
#include "retropico_theme.h"
#include "widget.h"
#include "filer.h"
#include "menu.h"
#include "settings.h"

namespace retropico {
    class Ui : public p2d::Widget {
    public:
        explicit Ui(p2d::Platform *platform);

        void onUpdate(p2d::Time delta) override;

        bool onInput(const uint16_t &buttons) override;

        void onDraw(const p2d::Utility::Vec4i &bounds) override;

        Config *getConfig() { return p_config; }

        Filer *getFiler() { return p_filer; }

        Menu *getMenu() { return p_menu; }

        Settings *getSettings() { return p_settings; }

        Overlay *getOverlay() { return p_overlay; }

        p2d::Platform *getPlatform() { return p_platform; }

        bool isDone() { return p_filer->isDone(); }

        // the loading screen, drawn now (rom copy, boot)
        void showLoading(const std::string &status, int pct);

        // a message box over the current screen, drawn now, kept for ms
        void showMessage(const std::string &text, uint32_t ms);

        // show the game list or the settings
        void showSettings(bool show);

        static Ui *getInstance();

    private:
        p2d::Platform *p_platform;
        Config *p_config;
        Overlay *p_overlay;
        Filer *p_filer;
        Menu *p_menu;
        Settings *p_settings;
        // auto-repeat
        uint16_t m_buttons_old = 0;
        p2d::Clock m_repeat_clock{};
        p2d::Clock m_idle_clock{};      // since the last button: the flash's free space is erased when idle
        p2d::Clock m_clock{};           // animations
        std::string m_message;
        p2d::Clock m_message_clock{};
        uint32_t m_message_ms = 0;

        void drawHeader();

        void drawFooter();
    };
}

#endif //RETROPICO_MAIN_H
