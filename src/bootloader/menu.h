//
// The bootloader's menu, see main.cpp
//

#ifndef BOOTLOADER_MENU_H
#define BOOTLOADER_MENU_H

#include <string>
#include <vector>
#include "platform.h"
#include "tests.h"

namespace retropico {
    // the last game's core can be started
    bool canResume();

    // the bootloader's screen: platform (stock clock unless Boot::cpuOverrideMhz) and drawing helpers
    class Screen {
    public:
        Screen();

        // clears the screen, draws the header (title on the right) and the footer
        struct Hint {
            const char *key;
            uint16_t color;
            const char *text;
        };

        void begin(const std::string &title, const std::vector<Hint> &hints);

        // a line of text, centered; y goes to the next line
        static void line(int16_t &y, const std::string &text, uint16_t color);

        void end() { m_platform->getDisplay()->flip(); }

        // new key presses (with repeat); 0 if none
        uint16_t keys();

        // wait for all the keys to be released (the one held at power-on, 2 s at most)
        void waitRelease();

        p2d::Platform *platform() { return m_platform; }

        static int16_t top();       // first text line

    private:
        p2d::Platform *m_platform;
        uint32_t m_key_time = 0;
    };

    class Menu {
    public:
        // result: of the test that just ended, shown first (and saved if it worked)
        explicit Menu(const TestState *result);

        void run();     // never returns on the device (reboots)

    private:
        enum Item { Resume, UiItem, MountSd, SdSpeed, Overclock, LcdSpeed, Bootsel, FormatFlash, Count };

        Screen m_screen;
        int m_index = 0;
        bool m_quit = false;

        void draw();

        void select();

        std::string value(int item);

        // a page of text; returns the key pressed among those of the hints
        uint16_t page(const std::string &title, const std::vector<std::pair<std::string, uint16_t>> &lines,
                      const std::vector<Screen::Hint> &hints, uint16_t keys);

        void showResult(TestState s);

        void testPage(TestKind kind);

        void mountSd();

        void formatFlash();

        void reboot(uint32_t magic);
    };
}

#endif //BOOTLOADER_MENU_H
