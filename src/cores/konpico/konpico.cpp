//
// konpico (Konami boards of 1989-1992: Teenage Mutant Ninja Turtles, Turtles in Time, Sunset Riders, X-Men, The
// Simpsons, Parodius Da!...) arcade core for retropico (RP2350 and Linux only)
//
// A standalone arcade core: built as sd:/cores/kon.bin, written to the arcade bank by the UI when a
// .kon game is launched.
//
// Games are .kon packs (external/cores/konpico/tools/konpack.py: MAME's zip, gfx pre-decoded), read in place
// from the flash file system like any other rom.
// Vertical games are turned into a 168x240 picture (rotate_line()): it needs a frame buffer (80 KB).
//
// Pico (same split as konpico's own front-end):
//   core 0: main CPU + Z80 + sample chip (kon_run_frame). Each visible line is a small snapshot of the
//           video registers, queued for core 1; the YM2151 writes and samples of each line
//           are queued too.
//   core 1: synthesizes the queued sound first (it must not run dry), then renders the queued
//           lines (288 to 320 pixels: centred on a 320 wide display, the middle 240 on a 240 wide one)
//           and streams them to the LCD (direct draw, no frame buffer).
//   The synthesized samples go back to core 0 through a ring, for the audio output.
// Linux: lines are drawn inline and flipped at the end of the frame; sound is synthesized inline.
//

#include "platform.h"
#include "konpico.h"
#include "retropico_osd.h"
#include "retropico_save.h"

extern "C" {
#include "kon.h"
}

#ifdef PICO_BUILD
#include "pico/multicore.h"
#include "hardware/sync.h"
#include "st7789.h"
#endif

using namespace retropico;
using namespace p2d;

#define KON_AUDIO_RATE 32000
#define KON_AUDIO_MAX_FRAMES 2048       // per emulated frame (~537)

static KonPico *s_core;
static SaveWatch s_save_watch;
static int s_disp_w, s_disp_h, s_out_w, s_crop;

// ---- vertical games: each line is a column of the upright picture, 320x224 scaled by 3/4 (pairs of
// pixels blended: small text stays readable) ----
#define ROT_W 168
#define ROT_H 240
static uint16_t *s_rot;                 // ROT_W x ROT_H, nullptr: horizontal game

static inline uint16_t blend(const uint32_t a, const uint32_t b) {
    return (uint16_t) ((a & b) + (((a ^ b) & 0xf7de) >> 1));
}

// clockwise (MAME's ROT90)
static void in_ram(rotate_line)(const uint16_t *px, const int y) {
    static uint16_t col[ROT_H];
    for (int i = 0, x = 0; i < ROT_H; i += 3, x += 4) {
        col[i] = px[x];
        col[i + 1] = blend(px[x + 1], px[x + 2]);
        col[i + 2] = px[x + 3];
    }
    const int m = y & 3;
    const int c = y / 4 * 3 + (m > 1 ? m - 1 : m);     // lines 1 and 2 share a column
    uint16_t *d = s_rot + ROT_W - 1 - c;
    if (m == 2) for (int i = 0; i < ROT_H; i++, d += ROT_W) *d = blend(*d, col[i]);
    else for (int i = 0; i < ROT_H; i++, d += ROT_W) *d = col[i];
}

#ifndef PICO_BUILD
static int16_t s_audio[KON_AUDIO_MAX_FRAMES * 2];
static int s_audio_frames;
#endif

#ifdef PICO_BUILD
// ---- video: line snapshots (core 0 -> core 1) ----
#define RING 32
static kon_line_t s_ring[RING];
static volatile uint32_t s_ring_head, s_ring_tail;     // written by core 0 / core 1
static volatile uint32_t s_lines_done;                  // lines fully rendered (core 1)
static uint16_t __attribute__((aligned(4))) s_lcd_line[2][KON_W];

static void in_ram(on_line)(const kon_line_t *l) {
    while (s_ring_head - s_ring_tail >= RING) __wfe();
    s_ring[s_ring_head % RING] = *l;
    __dmb();
    s_ring_head++;
    __sev();
}

// the core is about to overwrite a palette / sprite buffer: lines 1..n must be rendered
static void in_ram(video_wait)(uint32_t n) {
    while ((int32_t) (s_lines_done - n) < 0) __wfe();
}

// ---- sound: the chip writes of each line (core 0), synthesized on core 1 ----
#define SND_LINES 1024                  // ~4 frames of lines
#define SND_EVS 1024                    // when full, core 0 waits for core 1 (nothing is lost)
static uint8_t s_snd_line_n[SND_LINES];
static kon_snd_ev_t s_snd_ev[SND_EVS];
static volatile uint32_t s_sl_head, s_sl_tail, s_se_head, s_se_tail;

static void in_ram(on_events)(const kon_snd_ev_t *ev, int n) {
    while (s_sl_head - s_sl_tail >= SND_LINES || s_se_head - s_se_tail + (uint32_t) n > SND_EVS) __wfe();
    const uint32_t h = s_se_head;
    for (int i = 0; i < n; i++) s_snd_ev[(h + (uint32_t) i) % SND_EVS] = ev[i];
    s_snd_line_n[s_sl_head % SND_LINES] = (uint8_t) n;
    __dmb();
    s_se_head = h + (uint32_t) n;
    s_sl_head++;
    __sev();
}

// core 1: synthesize one queued line; 0 if none
static int in_ram(snd_step)() {
    if (s_sl_tail == s_sl_head) return 0;
    const int n = s_snd_line_n[s_sl_tail % SND_LINES];
    const uint32_t e = s_se_tail % SND_EVS;
    static kon_snd_ev_t tmp[256];
    const kon_snd_ev_t *ev = &s_snd_ev[e];
    if (e + (uint32_t) n > SND_EVS) {      // wraps: copy
        for (int i = 0; i < n; i++) tmp[i] = s_snd_ev[(e + (uint32_t) i) % SND_EVS];
        ev = tmp;
    }
    kon_snd_render_line(ev, n);
    __dmb();
    s_se_tail += (uint32_t) n;
    s_sl_tail++;
    __sev();
    return 1;
}

// synthesized samples (core 1) -> audio output (core 0, loop(): played straight from the ring)
#define AUDIO_RING 2048                 // stereo frames, power of two (64 ms, ~4 frames)
static int16_t s_audio_ring[AUDIO_RING * 2];
static volatile uint32_t s_ar_head, s_ar_tail;

static void in_ram(on_audio)(const int16_t *lr, int frames) {
    const uint32_t h = s_ar_head;
    const uint32_t room = AUDIO_RING - (h - s_ar_tail);
    if ((uint32_t) frames > room) frames = (int) room;      // core 0 is late: drop
    auto *dst = reinterpret_cast<uint32_t *>(s_audio_ring);
    const auto *src = reinterpret_cast<const uint32_t *>(lr);
    for (int i = 0; i < frames; i++) dst[(h + (uint32_t) i) & (AUDIO_RING - 1)] = src[i];
    __dmb();
    s_ar_head = h + (uint32_t) frames;
}

// play what core 1 synthesized (blocks while the output buffers are full); the ring part being
// played is released only afterwards, so core 1 doesn't overwrite it
static void in_ram(audio_play)(Audio *audio) {
    const uint32_t t = s_ar_tail;
    const uint32_t n = s_ar_head - t;
    if (!n) return;
    const uint32_t start = t & (AUDIO_RING - 1);
    const uint32_t first = n < AUDIO_RING - start ? n : AUDIO_RING - start;    // up to the wrap
    audio->play(&s_audio_ring[start * 2], (int) first);
    if (n > first) audio->play(s_audio_ring, (int) (n - first));
    __dmb();
    s_ar_tail = t + n;
}

// a line waiting for the LCD DMA: synthesize sound meanwhile (core 1 only: single consumer)
static void in_ram(lcd_idle)() {
    if (get_core_num() == 1) snd_step();
}

static volatile bool s_core1_run;

static void in_ram(core1_main)() {
    int buf = 0;
    while (s_core1_run) {
        // sound first: it must never run dry; the picture can wait
        while (snd_step()) {}
        if (s_ring_tail == s_ring_head) {
            __wfe();
            continue;
        }
        const kon_line_t *l = &s_ring[s_ring_tail % RING];
        const int y = l->line;
        Display *display = s_core->getDisplay();
        if (y == 0) {
            display->flush();   // previous frame's last line is on the wire
            const int h = s_rot ? ROT_H : KON_H;
            display->setDisplayBounds((int16_t) ((s_disp_w - s_out_w) / 2), (int16_t) ((s_disp_h - h) / 2),
                                      (int16_t) s_out_w, (int16_t) h);
        }
        uint16_t *d = s_lcd_line[buf];      // the other one may still be on the wire
        buf ^= 1;
        kon_render_line(l, d);
        if (s_rot) rotate_line(d, y);
        d += s_crop;
        // the snapshot is used: the core may reuse it
        __dmb();
        s_ring_tail++;
        s_lines_done++;
        __sev();
        if (s_rot) {
            // 240 rows sent while 224 lines come in
            for (int r = y * ROT_H / KON_H; r < (y + 1) * ROT_H / KON_H; r++) {
                d = s_lcd_line[buf];
                buf ^= 1;
                memcpy(d, s_rot + r * ROT_W, ROT_W * 2);
                Osd::line(d, r, ROT_W);
                display->put(d, ROT_W);
            }
        } else {
            Osd::line(d, y, s_out_w);
            display->put(d, (uint32_t) s_out_w);
        }
    }
    s_core->getDisplay()->flush();
    s_core1_run = true;     // acknowledge the stop
    while (true) __wfe();
}

static void core1_stop() {
    if (!s_core1_run) return;
    // everything queued done: lines drawn, sound synthesized
    while (s_ring_tail != s_ring_head || s_sl_tail != s_sl_head) tight_loop_contents();
    s_core1_run = false;
    __sev();
    while (!s_core1_run) tight_loop_contents();
    multicore_reset_core1();
    s_core1_run = false;
}

// flash writes (saves, config, "flash:" files) stop XIP: core 1 is stopped around them and
// restarted where it was
static bool s_core1_paused;

static void core1_flash_pause() {
    s_core1_paused = s_core1_run;
    core1_stop();
}

static void core1_flash_resume() {
    if (!s_core1_paused) return;
    s_core1_paused = false;
    s_core1_run = true;
    multicore_reset_core1();
    multicore_launch_core1(core1_main);
}
#else
static void on_line(const kon_line_t *l) {
    static uint16_t out[KON_W];
    kon_render_line(l, out);
    if (s_rot) {
        rotate_line(out, l->line);
        if (l->line == KON_H - 1)
            for (int r = 0; r < ROT_H; r++) {
                s_core->getDisplay()->setCursor((int16_t) ((s_disp_w - ROT_W) / 2), (int16_t) ((s_disp_h - ROT_H) / 2 + r));
                s_core->getDisplay()->put(s_rot + r * ROT_W, ROT_W);
            }
        return;
    }
    s_core->getDisplay()->setCursor((int16_t) ((s_disp_w - s_out_w) / 2), (int16_t) ((s_disp_h - KON_H) / 2 + l->line));
    s_core->getDisplay()->put(out + s_crop, (uint32_t) s_out_w);
}

static void on_audio(const int16_t *lr, int frames) {
    if (s_audio_frames + frames > KON_AUDIO_MAX_FRAMES) frames = KON_AUDIO_MAX_FRAMES - s_audio_frames;
    if (frames <= 0) return;
    memcpy(&s_audio[s_audio_frames * 2], lr, (size_t) frames * 4);
    s_audio_frames += frames;
}
#endif

KonPico::KonPico(const Display::Settings &displaySettings) : Core(displaySettings, Arcade) {
    s_core = this;
    s_disp_w = displaySettings.displaySize.x;
    s_disp_h = displaySettings.displaySize.y;
    // 4 output buffers of 256 frames (32 ms queued): the pool stays at 4 KB of the little RAM left
    getAudio()->setup(KON_AUDIO_RATE, 256);
    getAudio()->setGain(1.75f);     // about the same loudness as the other cores
}

// ---- save states: streamed block by block from/to the file ----
struct StateFile {
    const Io::File *file;
    uint32_t offset;
};

static int state_write(void *ctx, const void *data, uint32_t len) {
    auto *s = static_cast<StateFile *>(ctx);
    if (s->file->write(s->offset, len, static_cast<const char *>(data)) != (int32_t) len) return -1;
    s->offset += len;
    return 0;
}

static int state_read(void *ctx, void *data, uint32_t len) {
    auto *s = static_cast<StateFile *>(ctx);
    if (s->file->read(s->offset, len, static_cast<char *>(data)) != (int32_t) len) return -1;
    s->offset += len;
    return 0;
}

static void save_state(const std::string &path) {
    const Io::File file(path, Io::File::OpenMode::Write);
    if (!file.isOpen()) {
        printf("KonPico: could not open %s for writing\r\n", path.c_str());
        return;
    }
    StateFile s{&file, 0};
    const int ret = kon_state_save(state_write, &s);
    printf("KonPico: %s %s (%lu bytes)\r\n", ret ? "could not save state" : "state saved to",
           path.c_str(), (unsigned long) s.offset);
}

static void load_state(const std::string &path) {
    const Io::File file(path);
    if (!file.isOpen()) return;     // no state yet
    StateFile s{&file, 0};
    const int ret = kon_state_load(state_read, &s);
    printf("KonPico: %s %s\r\n", ret == 0 ? "state loaded from" : "ignoring state (other game/version):",
           path.c_str());
    if (ret) kon_reset();
}

// ---- EEPROM / NVRAM (.srm: raw bytes) ----
static void load_nvram(const std::string &path) {
    uint32_t size = 0;
    uint8_t *nv = kon_nvram(&size);
    if (!nv || !size) return;
    const Io::File file(path);
    if (!file.isOpen()) return;
    const int32_t n = file.read(0, size, reinterpret_cast<char *>(nv));
    printf("KonPico: nvram loaded from %s (%li bytes)\r\n", path.c_str(), (long) n);
}

static void save_nvram(const std::string &path) {
    uint32_t size = 0;
    const uint8_t *nv = kon_nvram(&size);
    if (!nv || !size) return;
    if (!writeSaveFile(path, nv, size)) {
        printf("KonPico: could not save nvram to %s\r\n", path.c_str());
        return;
    }
    printf("KonPico: nvram saved to %s\r\n", path.c_str());
}

bool KonPico::loadRom(const Io::File &file) {
    printf("KonPico::loadRom: %s\r\n", file.getName().c_str());
    m_romName = file.getName();
    m_sramPath = getSavesPath(Arcade) + "/" + Utility::removeExt(Utility::baseName(m_romName)) + ".srm";
    m_savePath = Utility::replace(m_sramPath, ".srm", ".sav");

#ifdef PICO_BUILD
    static const kon_audio_t audio = {KON_AUDIO_RATE, on_audio, on_events};   // synthesized on core 1
    kon_video_wait = video_wait;
#else
    static const kon_audio_t audio = {KON_AUDIO_RATE, on_audio, nullptr};     // synthesized inline
#endif
    kon_set_audio(&audio);
    const auto pack = reinterpret_cast<const uint8_t *>(file.getPtr());
    const int err = pack ? kon_load(pack, file.getLength()) : -1;
    if (err) {
        printf("KonPico::loadRom: not a valid .kon pack (error %d): make one with konpack.py\r\n", err);
        return false;
    }
    if (kon_vertical()) {
        s_rot = static_cast<uint16_t *>(calloc(ROT_W * ROT_H, 2));
        if (!s_rot) printf("KonPico: no memory to turn the picture: shown sideways\r\n");
    }
    // 288 to 320x224: centred, or its middle columns on a narrower display
    s_out_w = s_disp_w >= kon_width() ? kon_width() : s_disp_w;
    s_crop = (kon_width() - s_out_w) / 2;
    if (s_rot) {
        s_out_w = ROT_W;
        s_crop = 0;
    }
    kon_reset();
    printf("KonPico: %s '%s', %lu KB\r\n", kon_header()->name, kon_header()->title,
           (unsigned long) (file.getLength() >> 10));
    // EEPROM, then resume where the game was left (both saved by close())
    load_nvram(m_sramPath);
    if (resumeState()) load_state(m_savePath);
    setStateHandlers(save_state, load_state);     // in-game menu
    {
        uint32_t size = 0;
        const uint8_t *nv = kon_nvram(&size);
        s_save_watch.sync(nv, size);
    }

    getDisplay()->clear();
#ifdef PICO_BUILD
    getDisplay()->flush();
    st7789_idle = lcd_idle;
    s_core1_run = true;
    multicore_reset_core1();
    multicore_launch_core1(core1_main);
    io_flash_set_core1_pause(core1_flash_pause, core1_flash_resume);
#endif
    return true;
}

bool in_ram(KonPico::loop)() {
    if (!Core::loop()) {
#ifdef PICO_BUILD
        core1_stop();   // before anything writes to flash (config, saves)
#endif
        return false;
    }

    // A -> button 1, B -> button 2, SELECT + A -> button 3 (X-Men's mutant power...), START -> start.
    // SELECT alone -> coin, inserted when it is released (START + SELECT is the in-game menu)
    const uint16_t buttons = getInput()->getButtons();
    uint32_t pad = 0;
    if (buttons & Input::Button::UP) pad |= KON_UP;
    if (buttons & Input::Button::DOWN) pad |= KON_DOWN;
    if (buttons & Input::Button::LEFT) pad |= KON_LEFT;
    if (buttons & Input::Button::RIGHT) pad |= KON_RIGHT;
    static bool select_held, select_used;
    static int coin_frames;
    static Clock select_clock;      // since SELECT was last seen held
    if (buttons & Input::Button::B2) pad |= KON_B2;
    if (buttons & Input::Button::SELECT) {
        if (!select_held) select_used = false;
        select_held = true;
        select_clock.restart();
        if (buttons & Input::Button::B1) {
            pad |= KON_B3;
            select_used = true;
        }
    } else {
        if (buttons & Input::Button::B1) pad |= KON_B1;
        // (a longer gap: the in-game menu was opened with START + SELECT, not a coin)
        if (select_held && !select_used && select_clock.getElapsedTime().asMilliseconds() < 150) coin_frames = 6;
        select_held = false;
    }
    if (coin_frames) {
        coin_frames--;
        pad |= KON_COIN;
    }
    if (buttons & Input::Button::START) pad |= KON_START;
    kon_set_pad(0, pad);

#ifdef PICO_BUILD
    // pacing: a deadline per frame (the sound comes from core 1, a frame or so behind, so play()
    // alone can't pace); play() blocking when the output is full absorbs the drift between the
    // two clocks. Auto frameskip: skip the next render once more than half a frame late.
    static uint64_t deadline;
    static bool late, render = true;
    const uint32_t frame_us = kon_frame_us();
    if (!deadline) deadline = time_us_64() + frame_us;
    render = !(frameskip() && late && render);
    kon_run_frame(render, on_line);
    if (render) frameDrawn();       // pictures drawn (fps: frames emulated)
    static uint64_t t_last;     // the previous frame's end
    const uint64_t t = time_us_64();
    if (t < deadline) {
        busy_wait_until(from_us_since_boot(deadline));
        late = false;
    } else {
        // a whole frame of slack: the audio output paces the loop per buffer (up to ~8 ms at a time),
        // so on-time frames can end up to half a frame late; only skip when really behind
        late = t - deadline > frame_us;
        if (t - deadline > 4 * frame_us) deadline = t;      // way behind (loading, ...): restart
        // a skipped (cheap) frame still took a whole frame: the audio output paces the loop at real
        // time, the emulation is not behind. Restart from now, or one late moment (a pause, loading)
        // would skip every other frame forever.
        else if (!render && t_last && t - t_last > frame_us * 15 / 16) { deadline = t; late = false; }
    }
    deadline += frame_us;
    t_last = t;
    audio_play(getAudio());
#else
    s_audio_frames = 0;
    kon_run_frame(1, on_line);
    if (getOverlay()->isVisible()) getOverlay()->onDraw({});
    getDisplay()->flip();
    frameDrawn();
    // EEPROM / NVRAM: written a few seconds after the game changed it (not only when quitting)
    {
        uint32_t size = 0;
        const uint8_t *nv = kon_nvram(&size);
        if (s_save_watch.poll(nv, size)) save_nvram(m_sramPath);
    }

    if (s_audio_frames) getAudio()->play(s_audio, s_audio_frames);
#endif

    return true;
}

void KonPico::close() {
    printf("KonPico::close()\r\n");
#ifdef PICO_BUILD
    core1_stop();   // every queued line drawn and sound synthesized: the state is complete
    io_flash_set_core1_pause(nullptr, nullptr);
    st7789_idle = nullptr;
#endif
    save_nvram(m_sramPath);
    save_state(m_savePath);
}
