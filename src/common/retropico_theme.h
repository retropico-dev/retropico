//
// retropico's look: layout metrics for the render size and drawing helpers (dark synthwave theme,
// neon accents). Draws with the display's Adafruit GFX functions, in the UI (buffered display) and
// in game (the in-game menu, straight to the LCD).
//

#ifndef RETROPICO_THEME_H
#define RETROPICO_THEME_H

#include <string>
#include "platform.h"
#include "retropico_colors.h"

namespace retropico {
    class Theme {
    public:
        // layout for the current render size (call again if it changes)
        static void init(p2d::Display *display);

        static int16_t W, H;            // render size
        static bool big;                // full resolution (320x240, 240x240): smaller text, more rows
        static int16_t headerH, footerH, rowH, pad;
        static constexpr int16_t CW = 6, CH = 8;    // classic font cell at size 1

        // text (classic 6x8 font, scaled by size), clipped to the render area
        static void text(int16_t x, int16_t y, const std::string &str, uint16_t color, uint8_t size = 1);

        static void textCentered(int16_t cx, int16_t y, const std::string &str, uint16_t color, uint8_t size = 1);

        static void textRight(int16_t rx, int16_t y, const std::string &str, uint16_t color, uint8_t size = 1);

        // text clipped to [x, x + w): long strings scroll (marquee) when scrollMs > 0
        static void textClipped(int16_t x, int16_t y, int16_t w, const std::string &str, uint16_t color,
                                uint32_t scrollMs = 0);

        static int16_t textWidth(const std::string &str, uint8_t size = 1) {
            return (int16_t) (str.size() * CW * size);
        }

        // panel with a neon frame (1 px, plus a dim outer glow on big screens)
        static void panel(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t frame = NeonPink,
                          uint16_t fill = Panel);

        // horizontal line fading from color a (left) to color b (right)
        static void gradientLine(int16_t x, int16_t y, int16_t w, uint16_t a, uint16_t b);

        // button hint "[A] PLAY": returns the x after it
        static int16_t hint(int16_t x, int16_t y, const char *button, uint16_t color, const char *label);

        // progress bar, 0..100 (or -1: indeterminate, animated)
        static void progress(int16_t x, int16_t y, int16_t w, int16_t h, int pct);

        // battery icon, 6 squares: level 0..6. compact: narrower, for small headers
        static void battery(int16_t x, int16_t y, int level, bool compact = false);

        static int16_t batteryWidth(bool compact = false) { return compact ? 16 : 23; }

        static constexpr int16_t batteryH = 9;

        // squares to show for the battery's voltage, -1: no battery level on this board (no icon)
        static int batteryLevel();

        // chrome "RETROPICO" logo, centered on cx
        static void logo(int16_t cx, int16_t y, uint8_t size);

        // synthwave scene (sky, stars, striped sun, scrolling perspective grid), full screen
        static void scene(uint32_t ms);

        // the loading screen: scene, logo, a status line and a progress bar (pct < -1: no bar)
        static void loadingScreen(uint32_t ms, const std::string &status, int pct);

        static uint16_t blend(uint16_t a, uint16_t b, int t256);   // t256: 0 = a, 256 = b

    private:
        static p2d::Display *s_display;
    };
}

#endif //RETROPICO_THEME_H
