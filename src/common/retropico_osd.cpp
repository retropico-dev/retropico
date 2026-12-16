//
// In-game on-screen display (OSD) of the direct draw cores
//
#include "platform.h"
#include "retropico_osd.h"
#include "retropico_colors.h"

using namespace retropico;

volatile uint8_t Osd::s_volume = 0;
volatile bool Osd::s_visible = false;

// the volume bar: OSD_H lines from line OSD_Y, two thirds of the picture width, centred
#define OSD_Y 4
#define OSD_H 7

void in_ram(Osd::draw)(uint16_t *px, const int y, const int w) {
    if (y < OSD_Y || y >= OSD_Y + OSD_H || w < 16) return;
    const int bw = w * 2 / 3;
    uint16_t *p = px + (w - bw) / 2;
    if (y == OSD_Y || y == OSD_Y + OSD_H - 1) {
        for (int i = 0; i < bw; i++) p[i] = Red;
        return;
    }
    // inner part: filled up to the volume (0 - 100)
    const int fill = 1 + (bw - 2) * s_volume / 100;
    p[0] = p[bw - 1] = Red;
    for (int i = 1; i < bw - 1; i++) p[i] = i < fill ? Yellow : GrayDark;
}
