//
// s16pico (Sega System 16) arcade core for retropico (RP2350 and Linux only)
//
// A standalone arcade core: built as sd:/cores/s16.bin, written to the arcade bank by the UI when a
// .s16 game is launched.
//
// Games are .s16 packs (external/cores/s16pico/tools/s16pack.py: MAME's zip, gfx pre-decoded, FD1089 /
// FD1094 programs decrypted), read in place from the flash file system like any other rom.
// Fantasy Zone II (System 16C) has 256 KB of work RAM: in the PSRAM.
// Vertical games are turned into a 168x240 picture (rotate_line()): it needs a frame buffer (80 KB).
//
// Pico (same split as s16pico's own front-end):
//   core 0: 68000 + Z80 + MCU + speech chip (s16_run_frame). Each visible line is a small snapshot of the
//           video registers, queued for core 1; the YM2151 writes and speech samples of each line
//           are queued too.
//   core 1: renders the queued lines (320 pixels, or the middle 240 on a 240 wide display) and streams
//           them to the LCD (direct draw, no frame buffer).
//   The queued sound is synthesized by whichever core is waiting: core 0 for room in the line queue or
//   for the end of the frame, core 1 for the LCD or for a line. When it is late (SND_LAG), core 1 does
//   it before the picture: it must not run dry. The samples go to the audio output (core 0) through a ring.
// Linux: lines are drawn inline and flipped at the end of the frame; sound is synthesized inline.
//

#include "platform.h"
#include "s16pico.h"
#include "retropico_osd.h"
#include "retropico_save.h"

extern "C" {
#include "s16.h"
}

#ifdef PICO_BUILD
#include "pico/multicore.h"
#include "hardware/sync.h"
#include "hardware/clocks.h"
#include "st7789.h"
extern "C" {
#include "psram.h"
}
#endif

using namespace retropico;
using namespace p2d;

#define S16_AUDIO_RATE 32000
#define S16_AUDIO_MAX_FRAMES 2048       // per emulated frame (~533)

static S16Pico *s_core;
static int s_disp_w, s_disp_h, s_out_w, s_crop;

// ---- vertical games: each line is a column of the upright picture, 320x224 scaled by 3/4 (pairs of
// pixels blended: small text stays readable) ----
#define ROT_W 168
#define ROT_H 240
static uint16_t *s_rot;                 // ROT_W x ROT_H, nullptr: horizontal game

static inline uint16_t blend(const uint32_t a, const uint32_t b) {
    return (uint16_t) ((a & b) + (((a ^ b) & 0xf7de) >> 1));
}

static void in_ram(rotate_line)(const uint16_t *px, const int y, const bool cw) {
    static uint16_t col[ROT_H];
    for (int i = 0, x = 0; i < ROT_H; i += 3, x += 4) {
        col[i] = px[x];
        col[i + 1] = blend(px[x + 1], px[x + 2]);
        col[i + 2] = px[x + 3];
    }
    const int m = y & 3;
    const int c = y / 4 * 3 + (m > 1 ? m - 1 : m);     // lines 1 and 2 share a column
    uint16_t *d = s_rot + (cw ? ROT_W - 1 - c : c + ROT_W * (ROT_H - 1));
    const int step = cw ? ROT_W : -ROT_W;
    if (m == 2) for (int i = 0; i < ROT_H; i++, d += step) *d = blend(*d, col[i]);
    else for (int i = 0; i < ROT_H; i++, d += step) *d = col[i];
}

#ifndef PICO_BUILD
static int16_t s_audio[S16_AUDIO_MAX_FRAMES * 2];
static int s_audio_frames;
#endif

#ifdef PICO_BUILD
// ---- video: line snapshots (core 0 -> core 1) ----
#define RING 32
static s16_line_t s_ring[RING];
static volatile uint32_t s_ring_head, s_ring_tail;     // written by core 0 / core 1
static volatile uint32_t s_lines_done;                  // lines fully rendered (core 1)
static uint16_t __attribute__((aligned(4))) s_lcd_line[2][S16_W];

static int snd_step();

#ifdef RETROPICO_S16_STATS
static uint32_t s_wait_us, s_snd_us[2], s_render_us, s_lcd_us, s_emu_us;
#define STAT_BEGIN() const uint32_t st0_ = time_us_32()
#define STAT_END(v) (v) += time_us_32() - st0_
#else
#define STAT_BEGIN() do {} while (0)
#define STAT_END(v) do {} while (0)
#endif

static void in_ram(on_line)(const s16_line_t *l) {
    if (s_ring_head - s_ring_tail >= RING) {
        STAT_BEGIN();
        while (s_ring_head - s_ring_tail >= RING) if (!snd_step()) __wfe();
        STAT_END(s_wait_us);
    }
    s_ring[s_ring_head % RING] = *l;
    __dmb();
    s_ring_head++;
    __sev();
}

// the core is about to overwrite a palette / sprite buffer: lines 1..n must be rendered
static void in_ram(video_wait)(uint32_t n) {
    while ((int32_t) (s_lines_done - n) < 0) if (!snd_step()) __wfe();
}

// ---- sound: the chip writes of each line (core 0), synthesized on the core that has time ----
#define SND_LINES 1024                  // ~4 frames of lines
#define SND_EVS 2048                    // when full, core 0 synthesizes some (nothing is lost)
static uint8_t s_snd_line_n[SND_LINES];
static s16_snd_ev_t s_snd_ev[SND_EVS];
#define SND_LAG 160                     // lines (11 ms; the audio output has 32 ms queued)
static volatile uint32_t s_sl_head, s_sl_tail, s_se_head, s_se_tail;
static spin_lock_t *s_snd_lock;         // one core at a time, in order

static void in_ram(on_events)(const s16_snd_ev_t *ev, int n) {
    while (s_sl_head - s_sl_tail >= SND_LINES || s_se_head - s_se_tail + (uint32_t) n > SND_EVS)
        if (!snd_step()) __wfe();
    const uint32_t h = s_se_head;
    for (int i = 0; i < n; i++) s_snd_ev[(h + (uint32_t) i) % SND_EVS] = ev[i];
    s_snd_line_n[s_sl_head % SND_LINES] = (uint8_t) n;
    __dmb();
    s_se_head = h + (uint32_t) n;
    s_sl_head++;
    __sev();
}

// synthesize one queued line; 0 if none, or if the other core is doing it
static int in_ram(snd_step)() {
    if (s_sl_tail == s_sl_head || !spin_try_lock_unsafe(s_snd_lock)) return 0;
    if (s_sl_tail == s_sl_head) {           // the other core just did the last one
        spin_unlock_unsafe(s_snd_lock);
        return 0;
    }
    STAT_BEGIN();
    __dmb();
    const int n = s_snd_line_n[s_sl_tail % SND_LINES];
    const uint32_t e = s_se_tail % SND_EVS;
    static s16_snd_ev_t tmp[256];
    const s16_snd_ev_t *ev = &s_snd_ev[e];
    if (e + (uint32_t) n > SND_EVS) {      // wraps: copy
        for (int i = 0; i < n; i++) tmp[i] = s_snd_ev[(e + (uint32_t) i) % SND_EVS];
        ev = tmp;
    }
    s16_snd_render_line(ev, n);
    __dmb();
    s_se_tail = s_se_tail + (uint32_t) n;
    s_sl_tail = s_sl_tail + 1;
#ifdef RETROPICO_S16_STATS
    STAT_END(s_snd_us[get_core_num()]);
#endif
    spin_unlock_unsafe(s_snd_lock);
    __sev();
    return 1;
}

// synthesized samples (either core) -> audio output (core 0, loop(): played straight from the ring)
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

// a line waiting for the LCD DMA: synthesize sound meanwhile
static void in_ram(lcd_idle)() {
    if (get_core_num() == 1) snd_step();
}

static volatile bool s_core1_run;

static void in_ram(core1_main)() {
    int buf = 0;
    while (s_core1_run) {
        // late sound first: it must never run dry; the picture can wait
        while (s_sl_head - s_sl_tail > SND_LAG && snd_step()) {}
        if (s_ring_tail == s_ring_head) {
            if (!snd_step()) __wfe();
            continue;
        }
        const s16_line_t *l = &s_ring[s_ring_tail % RING];
        const int y = l->line;
        Display *display = s_core->getDisplay();
        if (y == 0) {
            display->flush();   // previous frame's last line is on the wire
            const int h = s_rot ? ROT_H : S16_H;
            display->setDisplayBounds((int16_t) ((s_disp_w - s_out_w) / 2), (int16_t) ((s_disp_h - h) / 2),
                                      (int16_t) s_out_w, (int16_t) h);
        }
        uint16_t *d = s_lcd_line[buf];      // the other one may still be on the wire
        buf ^= 1;
        {
            STAT_BEGIN();
            s16_render_line(l, d);
            STAT_END(s_render_us);
        }
        if (s_rot) rotate_line(d, y, s16_header()->vertical == 1);
        d += s_crop;
        // the snapshot is used: the core may reuse it
        __dmb();
        s_ring_tail++;
        s_lines_done++;
        __sev();
        STAT_BEGIN();
        if (s_rot) {
            // 240 rows sent while 224 lines come in
            for (int r = y * ROT_H / S16_H; r < (y + 1) * ROT_H / S16_H; r++) {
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
        STAT_END(s_lcd_us);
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
static void on_line(const s16_line_t *l) {
    static uint16_t out[S16_W];
    s16_render_line(l, out);
    if (s_rot) {
        rotate_line(out, l->line, s16_header()->vertical == 1);
        if (l->line == S16_H - 1)
            for (int r = 0; r < ROT_H; r++) {
                s_core->getDisplay()->setCursor((int16_t) ((s_disp_w - ROT_W) / 2), (int16_t) ((s_disp_h - ROT_H) / 2 + r));
                s_core->getDisplay()->put(s_rot + r * ROT_W, ROT_W);
            }
        return;
    }
    s_core->getDisplay()->setCursor((int16_t) ((s_disp_w - s_out_w) / 2), (int16_t) ((s_disp_h - S16_H) / 2 + l->line));
    s_core->getDisplay()->put(out + s_crop, (uint32_t) s_out_w);
}

static void on_audio(const int16_t *lr, int frames) {
    if (s_audio_frames + frames > S16_AUDIO_MAX_FRAMES) frames = S16_AUDIO_MAX_FRAMES - s_audio_frames;
    if (frames <= 0) return;
    memcpy(&s_audio[s_audio_frames * 2], lr, (size_t) frames * 4);
    s_audio_frames += frames;
}
#endif

S16Pico::S16Pico(const Display::Settings &displaySettings) : Core(displaySettings, Arcade) {
    s_core = this;
    s_disp_w = displaySettings.displaySize.x;
    s_disp_h = displaySettings.displaySize.y;
    // 4 output buffers of 256 frames (32 ms queued): the pool stays at 4 KB of the little RAM left
    getAudio()->setup(S16_AUDIO_RATE, 256);
    getAudio()->setGain(1.5f);     // about the same loudness as the other cores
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
        printf("S16Pico: could not open %s for writing\r\n", path.c_str());
        return;
    }
    StateFile s{&file, 0};
    const int ret = s16_state_save(state_write, &s);
    printf("S16Pico: %s %s (%lu bytes)\r\n", ret ? "could not save state" : "state saved to",
           path.c_str(), (unsigned long) s.offset);
}

static void load_state(const std::string &path) {
    const Io::File file(path);
    if (!file.isOpen()) return;     // no state yet
    StateFile s{&file, 0};
    const int ret = s16_state_load(state_read, &s);
    printf("S16Pico: %s %s\r\n", ret == 0 ? "state loaded from" : "ignoring state (other game/version):",
           path.c_str());
    if (ret) s16_reset();
}

// ---- battery-backed work RAM: settings, high scores (.srm: raw bytes). It is the game's whole work
// RAM and changes every frame: saved when leaving the game only ----
static void load_nvram(const std::string &path) {
    uint32_t size = 0;
    uint8_t *nv = s16_nvram(&size);
    if (!nv || !size) return;
    const Io::File file(path);
    if (!file.isOpen()) return;
    const int32_t n = file.read(0, size, reinterpret_cast<char *>(nv));
    printf("S16Pico: nvram loaded from %s (%li bytes)\r\n", path.c_str(), (long) n);
}

static void save_nvram(const std::string &path) {
    uint32_t size = 0;
    const uint8_t *nv = s16_nvram(&size);
    if (!nv || !size) return;
    if (!writeSaveFile(path, nv, size)) {
        printf("S16Pico: could not save nvram to %s\r\n", path.c_str());
        return;
    }
    printf("S16Pico: nvram saved to %s\r\n", path.c_str());
}

// ---- System 16C: the work RAM is too big for the SRAM ----
static uint8_t *ram_alloc(const uint32_t size) {
#ifdef PICO_BUILD
    psram_reinit_timing();      // the PSRAM clock follows the (overclocked) system clock
    return static_cast<uint8_t *>(__psram_malloc(size));
#else
    return static_cast<uint8_t *>(malloc(size));
#endif
}

bool S16Pico::loadRom(const Io::File &file) {
    printf("S16Pico::loadRom: %s\r\n", file.getName().c_str());
    m_romName = file.getName();
    m_sramPath = getSavesPath(Arcade) + "/" + Utility::removeExt(Utility::baseName(m_romName)) + ".srm";
    m_savePath = Utility::replace(m_sramPath, ".srm", ".sav");

#ifdef PICO_BUILD
    static const s16_audio_t audio = {S16_AUDIO_RATE, on_audio, on_events};   // synthesized on core 1
    s16_video_wait = video_wait;
#else
    static const s16_audio_t audio = {S16_AUDIO_RATE, on_audio, nullptr};     // synthesized inline
#endif
    s16_set_audio(&audio);
    const auto pack = reinterpret_cast<const uint8_t *>(file.getPtr());
    int err = pack && file.getLength() >= sizeof(s16_pack_t) ? 0 : -1;
    if (!err) {
        s16_ram_alloc = ram_alloc;
        err = s16_load(pack, file.getLength(), nullptr, 0);
    }
    if (err) {
        printf("S16Pico::loadRom: %s (error %d)\r\n",
               err == -5 ? "this game needs PSRAM" : "not a valid .s16 pack: make one with s16pack.py", err);
        return false;
    }
    if (s16_header()->vertical) {
        s_rot = static_cast<uint16_t *>(calloc(ROT_W * ROT_H, 2));
        if (!s_rot) printf("S16Pico: no memory to turn the picture: shown sideways\r\n");
    }
    // 320x224: the whole width, or its middle columns on a narrower display
    s_out_w = s_disp_w >= S16_W ? S16_W : s_disp_w;
    s_crop = (S16_W - s_out_w) / 2;
    if (s_rot) {
        s_out_w = ROT_W;
        s_crop = 0;
    }
    s16_reset();
    printf("S16Pico: %s '%s', %lu KB\r\n", s16_header()->name, s16_header()->title,
           (unsigned long) (file.getLength() >> 10));
    // work RAM, then resume where the game was left (both saved by close())
    load_nvram(m_sramPath);
    if (resumeState()) load_state(m_savePath);
    setStateHandlers(save_state, load_state);     // in-game menu

    getDisplay()->clear();
#ifdef PICO_BUILD
    getDisplay()->flush();
    s_snd_lock = spin_lock_init((uint) spin_lock_claim_unused(true));
    st7789_idle = lcd_idle;
    s_core1_run = true;
    multicore_reset_core1();
    multicore_launch_core1(core1_main);
    io_flash_set_core1_pause(core1_flash_pause, core1_flash_resume);
#endif
    return true;
}

bool in_ram(S16Pico::loop)() {
    if (!Core::loop()) {
#ifdef PICO_BUILD
        core1_stop();   // before anything writes to flash (config, saves)
#endif
        return false;
    }

    // A -> button 1, B -> button 2, SELECT + A -> button 3, SELECT + B -> button 4 (Passing Shot), START -> start.
    // SELECT alone -> coin, inserted when it is released (START + SELECT is the in-game menu)
    const uint16_t buttons = getInput()->getButtons();
    uint32_t pad = 0;
    if (buttons & Input::Button::UP) pad |= S16_UP;
    if (buttons & Input::Button::DOWN) pad |= S16_DOWN;
    if (buttons & Input::Button::LEFT) pad |= S16_LEFT;
    if (buttons & Input::Button::RIGHT) pad |= S16_RIGHT;
    static bool select_held, select_used;
    static int coin_frames;
    static Clock select_clock;      // since SELECT was last seen held
    if (buttons & Input::Button::SELECT) {
        if (!select_held) select_used = false;
        select_held = true;
        select_clock.restart();
        if (buttons & Input::Button::B1) {
            pad |= S16_B3;
            select_used = true;
        }
        if (buttons & Input::Button::B2) {
            pad |= S16_B4;
            select_used = true;
        }
    } else {
        if (buttons & Input::Button::B1) pad |= S16_B1;
        if (buttons & Input::Button::B2) pad |= S16_B2;
        // (a longer gap: the in-game menu was opened with START + SELECT, not a coin)
        if (select_held && !select_used && select_clock.getElapsedTime().asMilliseconds() < 150) coin_frames = 6;
        select_held = false;
    }
    if (coin_frames) {
        coin_frames--;
        pad |= S16_COIN;
    }
    if (buttons & Input::Button::START) pad |= S16_START;
    s16_set_pad(0, pad);

#ifdef PICO_BUILD
    // pacing: a deadline per frame (the sound comes from core 1, a frame or so behind, so play()
    // alone can't pace); play() blocking when the output is full absorbs the drift between the
    // two clocks. Auto frameskip: skip the next render once more than half a frame late.
    static uint64_t deadline;
    static bool late, render = true;
    const uint32_t frame_us = s16_frame_us();
    if (!deadline) deadline = time_us_64() + frame_us;
    render = !(frameskip() && late && render);
    {
        STAT_BEGIN();
        s16_run_frame(render, on_line);
        STAT_END(s_emu_us);
    }
    if (render) frameDrawn();       // pictures drawn (fps: frames emulated)
    static uint64_t t_last;     // the previous frame's end
    const uint64_t t = time_us_64();
    if (t < deadline) {
        // early: catch up with the sound
        while (time_us_64() < deadline) if (!snd_step()) tight_loop_contents();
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
#ifdef RETROPICO_S16_STATS
    static int frames, drawn;
    drawn += render;
    if (++frames == 300) {
        const float k = 1.0f / 1000.0f / (float) frames;
        printf("S16Pico: ms/frame: core 0 emulation %.2f (waits for core 1 %.2f), sound %.2f | core 1 picture "
               "%.2f, LCD wait %.2f, sound %.2f (%i drawn, %lu MHz)\r\n",
               (double) ((float) s_emu_us * k), (double) ((float) s_wait_us * k), (double) ((float) s_snd_us[0] * k),
               (double) ((float) s_render_us * k), (double) ((float) s_lcd_us * k), (double) ((float) s_snd_us[1] * k),
               drawn, (unsigned long) (clock_get_hz(clk_sys) / 1000000));
        s_emu_us = s_wait_us = s_render_us = s_lcd_us = s_snd_us[0] = s_snd_us[1] = 0;
        frames = drawn = 0;
    }
#endif
#else
    s_audio_frames = 0;
    s16_run_frame(1, on_line);
    if (getOverlay()->isVisible()) getOverlay()->onDraw({});
    getDisplay()->flip();
    frameDrawn();
    if (s_audio_frames) getAudio()->play(s_audio, s_audio_frames);
#endif

    return true;
}

void S16Pico::close() {
    printf("S16Pico::close()\r\n");
#ifdef PICO_BUILD
    core1_stop();   // every queued line drawn and sound synthesized: the state is complete
    io_flash_set_core1_pause(nullptr, nullptr);
    st7789_idle = nullptr;
#endif
    save_nvram(m_sramPath);
    save_state(m_savePath);
}
