//
// A small picture of the running game, for the save state slots of the in-game menu
//
#ifndef RETROPICO_SHOT_H
#define RETROPICO_SHOT_H

#include <cstdint>
#include <string>
#include "platform.h"

namespace retropico {
    // There is no frame buffer to take it from: the next picture is reduced while its lines go to the LCD
    // (Osd::line(), core 1 on the Pico). Kept in memory while the menu is open, stored next to the state
    // as a plain .bmp file.
    class Shot {
    public:
        static constexpr int MAX_W = 80, MAX_H = 60;

        // take the next picture: w x lines pixels, shown h lines high on the LCD.
        // false: not enough memory (or no picture size known yet)
        static bool arm(int w, int lines, int h);

        // a picture is waited for / is there
        static bool isArmed() { return s_state == Armed || s_state == Running; }

        static bool isReady() { return s_state == Ready; }

        // frees the memory. The line renderer must be stopped, or the picture ready.
        static void release();

        // write the picture to a file; no picture (memory, ...): removes the file, it would show an older state
        static bool save(const std::string &path);

        // draw a picture file, its top right corner at rx, y. false: no such file
        static bool draw(p2d::Display *display, const std::string &path, int16_t rx, int16_t y, uint16_t frame);

        // a picture line on its way to the LCD (see Osd::line)
        static void line(const uint16_t *px, int y, int w);

    private:
        enum State : uint8_t { Off, Armed, Running, Ready };

        static volatile uint8_t s_state;
    };
}

#endif //RETROPICO_SHOT_H
