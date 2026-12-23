//
// retropico's look, see retropico_theme.h
//

#include <cmath>
#include "retropico_theme.h"

using namespace p2d;
using namespace retropico;

Display *Theme::s_display = nullptr;
int16_t Theme::W = 240, Theme::H = 240;
bool Theme::big = true;
int16_t Theme::headerH = 20, Theme::footerH = 14, Theme::rowH = 13, Theme::pad = 6;

void Theme::init(Display *display) {
    s_display = display;
    W = display->getSize().x;
    H = display->getSize().y;
    big = W >= 200 && H >= 200;
    headerH = big ? 22 : 12;
    footerH = big ? 15 : 10;
    rowH = big ? 13 : 10;
    pad = big ? 6 : 2;
    display->setTextWrap(false);
}

uint16_t Theme::blend(uint16_t a, uint16_t b, int t) {
    if (t <= 0) return a;
    if (t >= 256) return b;
    const int r = ((a >> 11) * (256 - t) + (b >> 11) * t) >> 8;
    const int g = (((a >> 5) & 63) * (256 - t) + ((b >> 5) & 63) * t) >> 8;
    const int bl = ((a & 31) * (256 - t) + (b & 31) * t) >> 8;
    return (uint16_t) ((r << 11) | (g << 5) | bl);
}

// a horizontal span, clamped to the screen: whole chunks through putFast (no per pixel call)
static void span(Display *d, int x, int y, int w, uint16_t color) {
    if (y < 0 || y >= Theme::H) return;
    if (x < 0) {
        w += x;
        x = 0;
    }
    if (x + w > Theme::W) w = Theme::W - x;
    if (w <= 0) return;
    static uint16_t buf[64];
    static uint16_t bufColor = 0;
    static bool filled = false;
    if (!filled || bufColor != color) {
        for (auto &p: buf) p = color;
        bufColor = color;
        filled = true;
    }
    while (w > 0) {
        const int n = w < 64 ? w : 64;
        d->setCursor((int16_t) x, (int16_t) y);
        d->putFast(buf, n);
        x += n;
        w -= n;
    }
}

static void box(Display *d, int x, int y, int w, int h, uint16_t color) {
    for (int i = 0; i < h; i++) span(d, x, y + i, w, color);
}

void Theme::text(int16_t x, int16_t y, const std::string &str, uint16_t color, uint8_t size) {
    s_display->setTextSize(size);
    s_display->setTextColor(color);
    s_display->drawText(x, y, str);
    s_display->setTextSize(1);
}

void Theme::textCentered(int16_t cx, int16_t y, const std::string &str, uint16_t color, uint8_t size) {
    text((int16_t) (cx - textWidth(str, size) / 2), y, str, color, size);
}

void Theme::textRight(int16_t rx, int16_t y, const std::string &str, uint16_t color, uint8_t size) {
    text((int16_t) (rx - textWidth(str, size)), y, str, color, size);
}

void Theme::textClipped(int16_t x, int16_t y, int16_t w, const std::string &str, uint16_t color,
                        uint32_t scrollMs) {
    const int16_t tw = textWidth(str);
    int16_t off = 0;
    if (tw > w && scrollMs > 1200) {
        // pause, scroll to the end (40 px/s on big screens), pause, start over
        const int over = tw - w + CW;
        const int speed = big ? 40 : 20;
        const int cycle = 1200 + over * 1000 / speed + 1500;
        const int t = (int) (scrollMs % (uint32_t) cycle);
        off = (int16_t) (t < 1200 ? 0 : std::min(over, (t - 1200) * speed / 1000));
    }
    const auto old = s_display->getClipArea();
    s_display->setClipArea({x, y, w, CH});
    text((int16_t) (x - off), y, str, color);
    s_display->setClipArea(old);
}

void Theme::panel(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t frame, uint16_t fill) {
    if (big) {
        // outer glow: a dim copy of the frame color
        s_display->drawRect((int16_t) (x - 1), (int16_t) (y - 1), (int16_t) (w + 2), (int16_t) (h + 2),
                            blend(Night, frame, 90));
    }
    box(s_display, x, y, w, h, fill);
    s_display->drawRect(x, y, w, h, frame);
}

void Theme::gradientLine(int16_t x, int16_t y, int16_t w, uint16_t a, uint16_t b) {
    for (int i = 0; i < w; i += 4) span(s_display, x + i, y, std::min(4, w - i), blend(a, b, i * 256 / w));
}

int Theme::batteryLevel() {
    // a LiPo cell under a light load: the voltage falls slowly around 3.7 - 3.8 V, then quickly
    static constexpr float levels[6] = {3.50f, 3.62f, 3.70f, 3.79f, 3.90f, 4.03f};
    static int level = -1;
    const auto battery = Platform::instance()->getBattery();
    if (!battery || !battery->isAvailable()) return -1;
    const float v = battery->getVoltage();
    const auto count = [v](float margin) {
        int n = 0;
        while (n < 6 && v >= levels[n] + margin) n++;
        return n;
    };
    // a small margin around each step, or the last square would come and go
    if (level < 0) level = count(0);
    else level = std::max(count(0.02f), std::min(level, count(-0.02f)));
    return level;
}

void Theme::battery(int16_t x, int16_t y, int level, bool compact) {
    const int16_t sw = compact ? 1 : 2, w = (int16_t) (batteryWidth(compact) - (compact ? 1 : 2));
    const uint16_t color = level > 2 ? NeonGreen : level > 1 ? NeonYellow : NeonRed;
    const uint16_t frame = level > 1 ? TextDim : NeonRed;
    s_display->drawRect(x, y, w, batteryH, frame);
    s_display->fillRect((int16_t) (x + w), (int16_t) (y + 3), compact ? 1 : 2, batteryH - 6, frame);
    for (int i = 0; i < 6; i++)
        s_display->fillRect((int16_t) (x + 2 + i * (sw + 1)), (int16_t) (y + 2), sw, batteryH - 4,
                            i < level ? color : Grid);
}

int16_t Theme::hint(int16_t x, int16_t y, const char *button, uint16_t color, const char *label) {
    const std::string b = button;
    const int16_t bw = (int16_t) (textWidth(b) + 4);
    s_display->fillRoundRect(x, (int16_t) (y - 2), bw, CH + 3, 2, color);
    text((int16_t) (x + 2), y, b, TextDark);
    x = (int16_t) (x + bw + 3);
    text(x, y, label, TextDim);
    return (int16_t) (x + textWidth(label) + (big ? 9 : 5));
}

void Theme::progress(int16_t x, int16_t y, int16_t w, int16_t h, int pct) {
    s_display->drawRect(x, y, w, h, NeonCyan);
    box(s_display, x + 1, y + 1, w - 2, h - 2, Night);
    const int iw = w - 4, ih = h - 4;
    if (iw <= 0 || ih <= 0) return;
    if (pct < 0) {
        // indeterminate: a block bouncing along
        const int bw = iw / 4;
        static Clock clock;
        const int t = (int) ((clock.getElapsedTime().asMilliseconds() / 4) % (uint32_t) (2 * (iw - bw)));
        const int bx = t < iw - bw ? t : 2 * (iw - bw) - t;
        for (int i = 0; i < bw; i++)
            box(s_display, x + 2 + bx + i, y + 2, 1, ih, blend(NeonPink, NeonCyan, i * 256 / bw));
        return;
    }
    if (pct > 100) pct = 100;
    const int fw = iw * pct / 100;
    // pink to cyan, in 2 px steps
    for (int i = 0; i < fw; i += 2)
        box(s_display, x + 2 + i, y + 2, std::min(2, fw - i), ih, blend(NeonPink, NeonCyan, i * 256 / iw));
    if (h >= CH + 4) {
        const std::string p = std::to_string(pct) + "%";
        textCentered((int16_t) (x + w / 2), (int16_t) (y + (h - CH) / 2), p, TextLight);
    }
}

void Theme::logo(int16_t cx, int16_t y, uint8_t size) {
    const std::string str = "RETROPICO";
    const int16_t w = textWidth(str, size), h = (int16_t) (CH * size);
    const int16_t x = (int16_t) (cx - w / 2);
    // glow: offset copies in deep pink and purple
    const uint16_t glow = blend(Night, NeonPink, 110);
    text((int16_t) (x - 1), y, str, glow, size);
    text((int16_t) (x + 1), y, str, glow, size);
    text(x, (int16_t) (y + size), str, blend(Night, NeonPurple, 150), size);
    // chrome: bands from pale yellow (top) to orange and pink (bottom), through clip areas
    const auto old = s_display->getClipArea();
    const uint16_t bands[] = {RP_RGB(0xff, 0xfa, 0xd8), NeonYellow, NeonOrange, NeonPink};
    for (int i = 0; i < 4; i++) {
        const int16_t by = (int16_t) (y + h * i / 4), bh = (int16_t) (h * (i + 1) / 4 - h * i / 4);
        s_display->setClipArea({x, by, w, bh});
        text(x, y, str, bands[i], size);
    }
    s_display->setClipArea(old);
}

void Theme::scene(uint32_t ms) {
    auto d = s_display;
    const int horizon = H * 62 / 100;
    // sky: night blue at the top to purple, with a pink haze above the horizon
    for (int y = 0; y < horizon; y++) {
        const int t = y * 256 / horizon;
        uint16_t c = blend(Night, RP_RGB(0x3a, 0x10, 0x5c), t);
        if (y > horizon - horizon / 5) c = blend(c, RP_RGB(0x8a, 0x16, 0x6a), (y - (horizon - horizon / 5)) * 256 / (horizon / 5));
        span(d, 0, y, W, c);
    }
    // stars: fixed pseudo-random positions, some of them twinkling
    uint32_t seed = 0x2545f491;
    for (int i = 0; i < (big ? 70 : 25); i++) {
        seed = seed * 1103515245u + 12345u;
        const int sx = (int) ((seed >> 8) % (uint32_t) W);
        seed = seed * 1103515245u + 12345u;
        const int sy = (int) ((seed >> 8) % (uint32_t) (horizon * 2 / 3));
        const bool on = ((seed >> 20) & 3) || ((ms / 400 + i) % 5);
        if (on) d->put((int16_t) sx, (int16_t) sy, (seed >> 24) & 1 ? TextLight : NeonCyan);
    }
    // sun: yellow to pink, cut by stripes that thicken toward the horizon
    const int r = H * 22 / 100, cx = W / 2, cy = horizon - r * 2 / 5;
    for (int y = cy - r; y < horizon; y++) {
        const int dy = y - cy;
        if (dy * dy > r * r) continue;
        const int hw = (int) std::sqrt((float) (r * r - dy * dy));
        if (dy > -r / 4) {
            const int band = (dy + r / 4) * 8 / (r + r / 4);         // 0..7
            const int period = big ? 7 : 4;
            if ((y - cy + 64) % period < 1 + band / 3) continue;
        }
        span(d, cx - hw, y, hw * 2, blend(NeonYellow, NeonPink, (y - (cy - r)) * 256 / (2 * r)));
    }
    // ground
    const uint16_t ground = RP_RGB(0x12, 0x02, 0x24);
    for (int y = horizon; y < H; y++) span(d, 0, y, W, ground);
    // grid: lines from the vanishing point, and horizontal lines scrolling toward the viewer
    const int gh = H - horizon;
    for (int j = -12; j <= 12; j++) {
        const int xb = cx + j * W / 6;
        d->drawLine((int16_t) (cx + j * W / 40), (int16_t) horizon, (int16_t) xb, (int16_t) (H - 1),
                    blend(ground, NeonPink, 150));
    }
    const float phase = (float) (ms % 1000) / 1000.0f;
    for (int i = 0; i < 9; i++) {
        const float t = ((float) i + phase) / 9.0f;
        const int y = horizon + (int) ((float) gh * t * t);
        span(d, 0, y, W, blend(ground, NeonPink, 90 + (int) (t * 166)));
    }
    span(d, 0, horizon, W, NeonPink);
    if (big) span(d, 0, horizon - 1, W, blend(NeonPink, NeonYellow, 100));
}

void Theme::loadingScreen(uint32_t ms, const std::string &status, int pct) {
    scene(ms);
    const uint8_t logoSize = big ? (W >= 300 ? 4 : 3) : 2;
    const int16_t logoY = (int16_t) (H * 12 / 100);
    logo((int16_t) (W / 2), logoY, logoSize);
    const int16_t subY = (int16_t) (logoY + CH * logoSize + (big ? 6 : 3));
    if (big) textCentered((int16_t) (W / 2), subY, "RETRO GAMING ON A PICO", NeonCyan);
    // status panel at the bottom, over the grid
    const int16_t pw = (int16_t) (W * 80 / 100), ph = (int16_t) (pct < -1 ? CH + 8 : (big ? 34 : 24));
    const int16_t px = (int16_t) ((W - pw) / 2), py = (int16_t) (H - ph - (big ? 12 : 5));
    panel(px, py, pw, ph, NeonCyan, blend(Night, Panel, 128));
    textClipped((int16_t) (px + 4), (int16_t) (py + 4), (int16_t) (pw - 8), status, TextLight);
    if (pct >= -1) progress((int16_t) (px + 4), (int16_t) (py + CH + 8), (int16_t) (pw - 8),
                            (int16_t) (big ? 16 : 10), pct);
}
