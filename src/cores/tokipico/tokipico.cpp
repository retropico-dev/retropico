//
// tokipico (Toki, TAD 1989) arcade core for retropico (RP2350 and Linux only)
//
// A standalone arcade core: built as sd:/cores/tok.bin, written to the arcade bank by the UI when a
// .tok game is launched. Games are .tok packs (external/cores/tokipico/tools/tokipack.py, from the
// MAME "toki" set), read in place from the flash file system like any other rom.
//
// Pico:
//   core 0: 68000 + sound board (toki_run_frame); the frame's samples are played at its end.
//           Each visible line is a small snapshot of the scroll registers, queued for core 1.
//   core 1: renders the queued lines (256 pixels, RGB565) and streams them to the LCD (direct
//           draw): 256x224 centred, or 240x224 (8 pixels cropped per side) on a 240 pixel wide one.
// Linux: lines are drawn inline and flipped at the end of the frame.
//

#include "platform.h"
#include "tokipico.h"
#include "retropico_osd.h"

extern "C" {
#include "toki.h"
}

#ifdef PICO_BUILD
#include "pico/multicore.h"
#include "hardware/sync.h"
#endif

using namespace retropico;
using namespace p2d;

#define TOKI_AUDIO_RATE 32000

static TOKIPico *s_core;
static int s_disp_w, s_disp_h, s_out_w, s_crop;

#ifdef PICO_BUILD
// ---- video: line snapshots (core 0 -> core 1) ----
#define RING 32
static toki_line_t s_ring[RING];
static volatile uint32_t s_ring_head, s_ring_tail;     // written by core 0 / core 1
static volatile uint32_t s_lines_done;                  // lines fully rendered (core 1)
static uint16_t __attribute__((aligned(4))) s_lcd_line[2][TOKI_W];

static void in_ram(on_line)(const toki_line_t *l) {
    while (s_ring_head - s_ring_tail >= RING) __wfe();
    s_ring[s_ring_head % RING] = *l;
    __dmb();
    s_ring_head++;
    __sev();
}

// the core is about to change the sprite list: lines 1..n must be rendered
static void in_ram(video_wait)(uint32_t n) {
    while ((int32_t) (s_lines_done - n) < 0) __wfe();
}

static volatile bool s_core1_run;

static void in_ram(core1_main)() {
    int buf = 0;
    while (s_core1_run) {
        if (s_ring_tail == s_ring_head) {
            __wfe();
            continue;
        }
        const toki_line_t *l = &s_ring[s_ring_tail % RING];
        const int y = l->line;
        Display *display = s_core->getDisplay();
        if (y == 0) {
            display->flush();   // previous frame's last line is on the wire
            display->setDisplayBounds((int16_t) ((s_disp_w - s_out_w) / 2), (int16_t) ((s_disp_h - TOKI_H) / 2),
                                      (int16_t) s_out_w, (int16_t) TOKI_H);
        }
        uint16_t *d = s_lcd_line[buf];      // the other one may still be on the wire
        buf ^= 1;
        toki_render_line(l, d);
        __dmb();
        s_ring_tail++;
        s_lines_done++;
        __sev();
        Osd::line(d + s_crop, y, s_out_w);
        display->put(d + s_crop, (uint32_t) s_out_w);
    }
    s_core->getDisplay()->flush();
    s_core1_run = true;     // acknowledge the stop
    while (true) __wfe();
}

static void core1_stop() {
    if (!s_core1_run) return;
    while (s_ring_tail != s_ring_head) tight_loop_contents();     // every queued line drawn
    s_core1_run = false;
    __sev();
    while (!s_core1_run) tight_loop_contents();
    multicore_reset_core1();
    s_core1_run = false;
}

// flash writes (saves, config) stop XIP: core 1 is stopped around them and restarted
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
static void on_line(const toki_line_t *l) {
    static uint16_t out[TOKI_W];
    toki_render_line(l, out);
    s_core->getDisplay()->setCursor((int16_t) ((s_disp_w - s_out_w) / 2),
                                    (int16_t) ((s_disp_h - TOKI_H) / 2 + l->line));
    s_core->getDisplay()->put(out + s_crop, (uint32_t) s_out_w);
}
#endif

// the frame's samples (core 0, at the end of toki_run_frame); play() blocks while the output is full
static void in_ram(on_audio)(const int16_t *lr, int frames) {
    s_core->getAudio()->play(lr, frames);
}

TOKIPico::TOKIPico(const Display::Settings &displaySettings) : Core(displaySettings, Arcade) {
    s_core = this;
    s_disp_w = displaySettings.displaySize.x;
    s_disp_h = displaySettings.displaySize.y;
    s_out_w = s_disp_w >= TOKI_W ? TOKI_W : s_disp_w;
    s_crop = (TOKI_W - s_out_w) / 2;
    getAudio()->setup(TOKI_AUDIO_RATE, 256);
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
        printf("TOKIPico: could not open %s for writing\r\n", path.c_str());
        return;
    }
    StateFile s{&file, 0};
    const int ret = toki_state_save(state_write, &s);
    printf("TOKIPico: %s %s (%lu bytes)\r\n", ret ? "could not save state" : "state saved to",
           path.c_str(), (unsigned long) s.offset);
}

static void load_state(const std::string &path) {
    const Io::File file(path);
    if (!file.isOpen()) return;     // no state yet
    StateFile s{&file, 0};
    const int ret = toki_state_load(state_read, &s);
    printf("TOKIPico: %s %s\r\n", ret == 0 ? "state loaded from" : "ignoring state (other version):", path.c_str());
    if (ret) toki_reset();
}

bool TOKIPico::loadRom(const Io::File &file) {
    printf("TOKIPico::loadRom: %s\r\n", file.getName().c_str());
    m_romName = file.getName();
    m_savePath = getSavesPath(Arcade) + "/" + Utility::removeExt(Utility::baseName(m_romName)) + ".sav";

    static const toki_audio_t audio = {TOKI_AUDIO_RATE, on_audio};
    const auto pack = reinterpret_cast<const uint8_t *>(file.getPtr());
    const int err = pack ? toki_load(pack, file.getLength()) : -1;
    if (err) {
        printf("TOKIPico::loadRom: not a valid .tok pack (error %d): make one with tokipack.py\r\n", err);
        return false;
    }
    toki_set_audio(&audio);
    toki_reset();
    printf("TOKIPico: %s '%s', %lu KB\r\n", toki_header()->name, toki_header()->title,
           (unsigned long) (file.getLength() >> 10));
    if (resumeState()) load_state(m_savePath);     // resume where the game was left (saved by close())
    setStateHandlers(save_state, load_state);     // in-game menu

    getDisplay()->clear();
#ifdef PICO_BUILD
    getDisplay()->flush();
    toki_video_wait = video_wait;
    s_core1_run = true;
    multicore_reset_core1();
    multicore_launch_core1(core1_main);
    io_flash_set_core1_pause(core1_flash_pause, core1_flash_resume);
#endif
    return true;
}

bool in_ram(TOKIPico::loop)() {
    if (!Core::loop()) {
#ifdef PICO_BUILD
        core1_stop();   // before anything writes to flash (config, saves)
#endif
        return false;
    }

    // retropico A -> attack, B -> jump, SELECT -> coin (SELECT + START quits)
    const uint16_t buttons = getInput()->getButtons();
    uint32_t pad = 0;
    if (buttons & Input::Button::UP) pad |= TOKI_UP;
    if (buttons & Input::Button::DOWN) pad |= TOKI_DOWN;
    if (buttons & Input::Button::LEFT) pad |= TOKI_LEFT;
    if (buttons & Input::Button::RIGHT) pad |= TOKI_RIGHT;
    if (buttons & Input::Button::B1) pad |= TOKI_B1;
    if (buttons & Input::Button::B2) pad |= TOKI_B2;
    if (buttons & Input::Button::SELECT) pad |= TOKI_COIN;
    if (buttons & Input::Button::START) pad |= TOKI_START;
    toki_set_pad(0, pad);

#ifdef PICO_BUILD
    // pacing: the audio output (play() blocks while its buffers are full), plus a per-frame deadline
    // for auto frameskip: skip the next render once more than half a frame late
    static uint64_t deadline;
    static bool late, render = true;
    const uint32_t frame_us = toki_frame_us();
    if (!deadline) deadline = time_us_64() + frame_us;
    render = !(frameskip() && late && render);
    toki_run_frame(render, on_line);
    if (render) frameDrawn();       // pictures drawn (fps: frames emulated)
    static uint64_t t_last;     // the previous frame's end
    const uint64_t t = time_us_64();
    if (t < deadline) {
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
#else
    toki_run_frame(1, on_line);
    if (getOverlay()->isVisible()) getOverlay()->onDraw({});
    getDisplay()->flip();
    frameDrawn();
#endif

    return true;
}

void TOKIPico::close() {
    printf("TOKIPico::close()\r\n");
#ifdef PICO_BUILD
    core1_stop();   // every queued line drawn: the state is complete
    io_flash_set_core1_pause(nullptr, nullptr);
#endif
    save_state(m_savePath);
}
