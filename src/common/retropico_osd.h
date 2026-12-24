//
// In-game on-screen display (OSD) of the direct draw cores
//
#ifndef RETROPICO_OSD_H
#define RETROPICO_OSD_H

#include <cstdint>
#include "retropico_shot.h"

namespace retropico {
    // The cores stream their lines straight to the LCD (no frame buffer to draw widgets into), so
    // the in-game volume bar is drawn into those lines: the overlay (core 0) sets it, the line
    // renderer (core 1 on the Pico) calls line() on each picture line before sending it.
    class Osd {
    public:
        static void showVolume(uint8_t volume) {
            s_volume = volume;
            s_visible = true;
        }

        static void hide() { s_visible = false; }

        // fps counter (top left): frames emulated / drawn per second, or off
        static void showFps(bool on, uint8_t fps = 0, uint8_t drawn = 0) {
            s_fps = fps;
            s_drawn = drawn;
            s_fps_on = on;
        }

        // draws the OSD part of picture line y (0: first line of the picture) into px (w pixels)
        static inline void line(uint16_t *px, const int y, const int w) {
            if (y == 0) {
                s_lines = (int16_t) (s_y + 1);      // of the previous picture
                s_width = (int16_t) w;
            }
            s_y = (int16_t) y;
            if (Shot::isArmed()) Shot::line(px, y, w);      // without the OSD
            if (s_visible || (s_fps_on && y < 14)) draw(px, y, w);
        }

        // size of the game's picture (as the core sends it: some repeat lines for the LCD), 0: none yet
        static int width() { return s_width; }

        static int lines() { return s_lines; }

    private:
        static void draw(uint16_t *px, int y, int w);

        static void drawFps(uint16_t *px, int y, int w);

        static volatile uint8_t s_volume;
        static volatile bool s_visible;
        static volatile bool s_fps_on;
        static volatile uint8_t s_fps, s_drawn;
        static volatile int16_t s_y, s_lines, s_width;
    };
}

#endif //RETROPICO_OSD_H
