//
// In-game on-screen display (OSD) of the direct draw cores
//
#include "platform.h"
#include "retropico_osd.h"
#include "retropico_colors.h"

using namespace retropico;

volatile uint8_t Osd::s_volume = 0;
volatile bool Osd::s_visible = false;
volatile bool Osd::s_fps_on = false;
volatile uint8_t Osd::s_fps = 0, Osd::s_drawn = 0;
volatile int16_t Osd::s_y = -1, Osd::s_lines = 0, Osd::s_width = 0;

// 3x5 digits (and '/'), a row per 3 bits, drawn 2x: the fps counter
static const uint16_t s_digits[11] = {
    0x7B6F, 0x2C97, 0x73E7, 0x73CF, 0x5BC9, 0x79CF, 0x79EF, 0x7249, 0x7BEF, 0x7BCF, 0x12A4
};

// "fps/drawn" at the top left (lines 1..13): a dark box, green digits (yellow while frames are skipped)
void in_ram(Osd::drawFps)(uint16_t *px, const int y, const int w) {
    if (y < 1 || y >= 14) return;
    uint8_t chars[8];
    int n = 0;
    const auto put = [&](uint8_t v) {
        if (v >= 100) chars[n++] = (uint8_t) (v / 100);
        if (v >= 10) chars[n++] = (uint8_t) (v / 10 % 10);
        chars[n++] = (uint8_t) (v % 10);
    };
    put(s_fps);
    const bool skipping = s_drawn + 1 < s_fps;
    if (skipping) {
        chars[n++] = 10;
        put(s_drawn);
    }
    const int bw = n * 8 + 4;
    if (bw + 2 > w) return;
    uint16_t *p = px + 2;
    for (int i = 0; i < bw; i++) p[i] = Night;
    const int gy = (y - 3) / 2;     // glyph row (2x), lines 3..12
    if (y < 3 || gy > 4) return;
    const uint16_t color = skipping ? NeonYellow : NeonGreen;
    for (int c = 0; c < n; c++) {
        const uint16_t g = s_digits[chars[c]];
        for (int gx = 0; gx < 3; gx++) {
            if (g >> (14 - (gy * 3 + gx)) & 1) p[2 + c * 8 + gx * 2] = p[3 + c * 8 + gx * 2] = color;
        }
    }
}

// the volume bar: OSD_H lines from line OSD_Y, two thirds of the picture width, centred
#define OSD_Y 4
#define OSD_H 7

void in_ram(Osd::draw)(uint16_t *px, const int y, const int w) {
    if (s_fps_on) drawFps(px, y, w);
    if (!s_visible) return;
    if (y < OSD_Y || y >= OSD_Y + OSD_H || w < 16) return;
    const int bw = w * 2 / 3;
    uint16_t *p = px + (w - bw) / 2;
    if (y == OSD_Y || y == OSD_Y + OSD_H - 1) {
        for (int i = 0; i < bw; i++) p[i] = NeonCyan;
        return;
    }
    // inner part: filled up to the volume (0 - 100)
    const int fill = 1 + (bw - 2) * s_volume / 100;
    p[0] = p[bw - 1] = NeonCyan;
    for (int i = 1; i < bw - 1; i++) p[i] = i < fill ? NeonPink : Night;
}
