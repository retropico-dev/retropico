//
// A small picture of the running game, for the save state slots of the in-game menu
//
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include "retropico_shot.h"
#include "retropico_save.h"

using namespace p2d;
using namespace retropico;

volatile uint8_t Shot::s_state = Shot::Off;

namespace {
    // 16 bit BMP (RGB565), bottom line first
    constexpr uint32_t BMP_HEADER = 66;

    struct Buffer {
        uint16_t sum[3][Shot::MAX_W];       // the picture line being reduced: red, green, blue
        uint8_t count[Shot::MAX_W];         // pixels per column
        uint16_t pad;                       // the pixels, after the 66 bytes of the header, on 4 bytes
        uint8_t bmp[BMP_HEADER + Shot::MAX_W * Shot::MAX_H * 2];
    };

    Buffer *s_buf = nullptr;
    int s_w, s_lines;       // the game's picture
    int s_tw, s_th;         // the small one
    int s_rows;             // lines added to the current one

    void put16(uint8_t *p, uint32_t v) {
        p[0] = (uint8_t) v;
        p[1] = (uint8_t) (v >> 8);
    }

    void put32(uint8_t *p, uint32_t v) {
        put16(p, v);
        put16(p + 2, v >> 16);
    }

    uint32_t get32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t) p[3] << 24; }
}

bool Shot::arm(int w, int lines, int h) {
    release();
    if (w < MAX_W || lines < MAX_H || h < MAX_H) return false;
#ifdef PICO_BUILD
    // never the last memory: files need some to save the state. (With a PSRAM, malloc() uses that instead.)
    if (Utility::getPSRAMSize() <= 0 && Utility::getFreeHeap() < (int) sizeof(Buffer) + 8 * 1024) return false;
#endif
    s_buf = static_cast<Buffer *>(calloc(1, sizeof(Buffer)));
    if (!s_buf) return false;
    s_w = w;
    s_lines = lines;
    // same proportions as on the LCD; an even width (BMP lines are multiples of 4 bytes)
    s_tw = MAX_W;
    s_th = h * MAX_W / w;
    if (s_th > MAX_H) {
        s_th = MAX_H;
        s_tw = std::min(MAX_W, (w * MAX_H / h + 1) & ~1);
    }
    for (int x = 0; x < w; x++) s_buf->count[x * s_tw / w]++;
    s_state = Armed;
    return true;
}

void Shot::release() {
    s_state = Off;
    free(s_buf);
    s_buf = nullptr;
}

void Shot::line(const uint16_t *px, const int y, const int w) {
    if (s_state == Armed && y == 0) {
        memset(s_buf->sum, 0, sizeof(s_buf->sum));
        s_rows = 0;
        s_state = Running;
    }
    if (s_state != Running) return;
    if (w != s_w || y >= s_lines) {     // the picture size just changed: no picture
        s_state = Off;
        return;
    }
    uint16_t *r = s_buf->sum[0], *g = s_buf->sum[1], *b = s_buf->sum[2];
    int acc = 0, c = 0;
    for (int x = 0; x < w; x++) {
        const uint32_t p = px[x];
        r[c] += p >> 11;
        g[c] += p >> 5 & 63;
        b[c] += p & 31;
        acc += s_tw;                    // c = (x + 1) * tw / w
        if (acc >= w) {
            acc -= w;
            c++;
        }
    }
    s_rows++;
    // the last line of this small one
    const int row = y * s_th / s_lines;
    if (y + 1 < s_lines && (y + 1) * s_th / s_lines == row) return;
    auto *out = reinterpret_cast<uint16_t *>(s_buf->bmp + BMP_HEADER) + (s_th - 1 - row) * s_tw;
    for (int i = 0; i < s_tw; i++) {
        const uint32_t n = s_buf->count[i] * s_rows, half = n / 2;
        out[i] = (uint16_t) ((r[i] + half) / n << 11 | (g[i] + half) / n << 5 | (b[i] + half) / n);
    }
    memset(s_buf->sum, 0, sizeof(s_buf->sum));
    s_rows = 0;
    if (y + 1 < s_lines) return;
    __sync_synchronize();
    s_state = Ready;
}

bool Shot::save(const std::string &path) {
    if (s_state != Ready) {
        if (Io::fileExists(path)) Io::remove(path);
        return false;
    }
    const uint32_t size = s_tw * s_th * 2;
    uint8_t *h = s_buf->bmp;
    memset(h, 0, BMP_HEADER);
    h[0] = 'B';
    h[1] = 'M';
    put32(h + 2, BMP_HEADER + size);
    put32(h + 10, BMP_HEADER);
    put32(h + 14, 40);
    put32(h + 18, s_tw);
    put32(h + 22, s_th);
    put16(h + 26, 1);
    put16(h + 28, 16);
    put32(h + 30, 3);               // BI_BITFIELDS
    put32(h + 34, size);
    put32(h + 54, 0xf800);
    put32(h + 58, 0x07e0);
    put32(h + 62, 0x001f);
    return writeSaveFile(path, h, BMP_HEADER + size);
}

bool Shot::draw(Display *display, const std::string &path, int16_t rx, int16_t y, uint16_t frame) {
    if (!Io::fileExists(path)) return false;
    const Io::File file(path);
    uint8_t h[BMP_HEADER];
    if (!file.isOpen() || file.read(0, sizeof(h), reinterpret_cast<char *>(h)) != (int32_t) sizeof(h)) return false;
    const uint32_t w = get32(h + 18), n = get32(h + 22);
    if (h[0] != 'B' || h[1] != 'M' || get32(h + 10) != BMP_HEADER || h[28] != 16
        || w < 2 || w > MAX_W || (w & 1) || n < 1 || n > MAX_H) return false;
    const auto x = (int16_t) (rx - (int) w - 1);
    display->drawRect((int16_t) (x - 1), y, (int16_t) (w + 2), (int16_t) (n + 2), frame);
    uint16_t row[MAX_W];
    for (uint32_t i = 0; i < n; i++) {      // from the bottom, as in the file
        if (file.read(BMP_HEADER + i * w * 2, w * 2, reinterpret_cast<char *>(row)) != (int32_t) (w * 2)) break;
        display->setCursor(x, (int16_t) (y + n - i));
        display->put(row, w);
        display->flush();       // sent by DMA: before the next line replaces it
    }
    return true;
}
