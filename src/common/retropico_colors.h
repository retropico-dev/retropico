//
// Created by cpasjuste on 17/11/24.
//
// retropico's palette (RGB565): a dark "synthwave" theme with neon accents
//

#ifndef RETROPICO_COLORS_H
#define RETROPICO_COLORS_H

#include <cstdint>

// 8-bit-per-channel color to RGB565
#define RP_RGB(r, g, b) ((uint16_t) ((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

enum Color : uint16_t {
    // backgrounds
    Night = RP_RGB(0x0b, 0x0b, 0x1a),       // screen background
    Panel = RP_RGB(0x16, 0x14, 0x30),       // panels, menus
    PanelLight = RP_RGB(0x24, 0x1e, 0x4a),
    RowAlt = RP_RGB(0x11, 0x10, 0x24),      // every other list row
    Grid = RP_RGB(0x34, 0x1c, 0x5c),        // separators, scroll bar track
    SelectBg = RP_RGB(0x4a, 0x0c, 0x3e),    // selected row
    // neon accents
    NeonPink = RP_RGB(0xff, 0x2a, 0x9d),
    NeonCyan = RP_RGB(0x00, 0xe5, 0xff),
    NeonYellow = RP_RGB(0xff, 0xe6, 0x4d),
    NeonGreen = RP_RGB(0x39, 0xff, 0x6a),
    NeonPurple = RP_RGB(0xa5, 0x5c, 0xff),
    NeonOrange = RP_RGB(0xff, 0x8a, 0x1f),
    NeonRed = RP_RGB(0xff, 0x33, 0x4d),
    // text
    TextLight = RP_RGB(0xe6, 0xf0, 0xff),
    TextDim = RP_RGB(0x7a, 0x86, 0xb0),
    TextDark = RP_RGB(0x08, 0x08, 0x10),
    // older names (cores, widgets)
    Black = 0x0000,
    White = 0xFFFF,
    Red = NeonPink,
    Yellow = NeonYellow,
    YellowLight = TextLight,
    Green = NeonGreen,
    GreenDark = RP_RGB(0x0a, 0x50, 0x28),
    Blue = NeonCyan,
    Gray = TextDim,
    GrayDark = Panel
};

#endif //RETROPICO_COLORS_H
