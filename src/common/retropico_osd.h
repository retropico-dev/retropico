//
// In-game on-screen display (OSD) of the direct draw cores
//
#ifndef RETROPICO_OSD_H
#define RETROPICO_OSD_H

#include <cstdint>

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

        // draws the OSD part of picture line y (0: first line of the picture) into px (w pixels)
        static inline void line(uint16_t *px, const int y, const int w) {
            if (s_visible) draw(px, y, w);
        }

    private:
        static void draw(uint16_t *px, int y, int w);

        static volatile uint8_t s_volume;
        static volatile bool s_visible;
    };
}

#endif //RETROPICO_OSD_H
