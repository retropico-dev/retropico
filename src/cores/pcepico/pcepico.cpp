//
// pcepico (PC Engine / TurboGrafx-16 HuCard) core for retropico (RP2040, RP2350 and Linux)
//
// Pico: core 0 runs the emulation (HuC6280, VDC, PSG) and draws each line in RGB565 (256 to 512
// pixels); the line goes into a small ring, core 1 fits it to the display width and streams it to
// the LCD (direct draw, no frame buffer). Lines up to the display width are centred, up to 5/4 of
// it are cropped to their centre, wider ones (512) are scaled down.
// Linux: lines are fitted inline and flipped at the end of the frame.
//

#include "platform.h"
#include "pcepico.h"
#include "retropico_osd.h"
#include "retropico_save.h"

extern "C" {
#include "pce.h"
}

#ifdef PICO_BUILD
// emulation behind real time (us), for the auto frameskip. Reset whenever the audio output was full:
// emulation is then ahead of the audio, the clock that matters. Without that, time lost while the
// audio ran dry (a heavy stretch) was never paid back, and the core kept skipping every other frame.
static int32_t lag_us;
#endif
#ifdef PICO_BUILD
#include "pico/multicore.h"
#include "hardware/sync.h"
#endif

using namespace retropico;
using namespace p2d;

#define PCE_AUDIO_RATE 32000
#define PCE_AUDIO_MAX_FRAMES 1024  // per emulated frame (~535)

static PCEPico *s_core;
static SaveWatch s_save_watch;
static int s_disp_w, s_disp_h;

static int16_t s_audio[PCE_AUDIO_MAX_FRAMES * 2];
static int s_audio_frames;

static void in_ram(on_audio)(const int16_t *lr, int frames) {
    if (s_audio_frames + frames > PCE_AUDIO_MAX_FRAMES) frames = PCE_AUDIO_MAX_FRAMES - s_audio_frames;
    if (frames <= 0) return;
    memcpy(&s_audio[s_audio_frames * 2], lr, (size_t) frames * 4);
    s_audio_frames += frames;
}

#ifdef PICO_BUILD
// Core 1 draws the lines the emulation queues (pce_async) and sends them to the lcd: a line is drawn
// while the previous one is on the wire (dma).
static volatile bool s_core1_run;
static uint16_t __attribute__((aligned(4))) s_lines[2][PCE_LINE_BUF];

// fit a drawn line of w pixels to win_w pixels, in its buffer: crop, scale down or centre
static uint16_t *in_ram(fit_line)(uint16_t *s, int w, int win_w) {
    if (w == win_w) return s;
    if (w < win_w) {
        // narrower than the first line of the picture
        const int pad = (win_w - w) / 2;
        for (int x = w - 1; x >= 0; x--) s[pad + x] = s[x];
        for (int x = 0; x < pad; x++) s[x] = 0;
        for (int x = pad + w; x < win_w; x++) s[x] = 0;
        return s;
    }
    if (w * 4 <= win_w * 5) return s + (w - win_w) / 2;
    const uint32_t step = ((uint32_t) w << 16) / (uint32_t) win_w;
    uint32_t p = 0;
    for (int x = 0; x < win_w; x++, p += step) s[x] = s[p >> 16];
    return s;
}

static void in_ram(core1_main)() {
    Display *display = s_core->getDisplay();
    int buf = 0, win_w = s_disp_w;
    while (s_core1_run || pce_lines_queued()) {
        const pce_line_t *l = pce_line_get();
        if (!l) {
            __wfe();
            continue;
        }
        const int y = l->y, w = l->w;
        if (y == 0) {
            display->flush();   // previous frame's last line is on the wire
            win_w = w < s_disp_w ? w : s_disp_w;
            display->setDisplayBounds((int16_t) ((s_disp_w - win_w) / 2), (int16_t) ((s_disp_h - PCE_H) / 2),
                                      (int16_t) win_w, PCE_H);
        }
        uint16_t *dst = pce_line_draw(l, s_lines[buf]);
        pce_line_done();        // the emulation may change what it showed
        buf ^= 1;
        dst = fit_line(dst, w, win_w);
        Osd::line(dst, y, win_w);
        display->put(dst, (uint32_t) win_w);    // waits for the previous line
    }
    display->flush();
    s_core1_run = true;     // acknowledge the stop
    while (true) __wfe();
}

static void core1_stop() {
    if (!s_core1_run) return;
    s_core1_run = false;    // core 1 sends what is queued, then acknowledges
    __sev();
    while (!s_core1_run) tight_loop_contents();
    multicore_reset_core1();
    s_core1_run = false;
}

// flash writes (saves, config, "flash:" files) stop XIP: core 1 is stopped around them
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
// fit a line of w pixels to win_w pixels (centre, crop or scale down)
static void fit_line(uint16_t *d, const uint16_t *s, int w, int win_w) {
    if (w <= win_w) {
        const int pad = (win_w - w) / 2;
        for (int x = 0; x < pad; x++) d[x] = 0;
        for (int x = 0; x < w; x++) d[pad + x] = s[x];
        for (int x = pad + w; x < win_w; x++) d[x] = 0;
    } else if (w * 4 <= win_w * 5) {
        s += (w - win_w) / 2;
        for (int x = 0; x < win_w; x++) d[x] = s[x];
    } else {
        const uint32_t step = ((uint32_t) w << 16) / (uint32_t) win_w;
        uint32_t p = 0;
        for (int x = 0; x < win_w; x++, p += step) d[x] = s[p >> 16];
    }
}

static uint16_t s_line[PCE_MAX_W];
static int s_win_w;

static void on_line(int y, const uint16_t *px, int w) {
    if (y == 0) s_win_w = w < s_disp_w ? w : s_disp_w;
    fit_line(s_line, px, w, s_win_w);
    s_core->getDisplay()->setCursor((int16_t) ((s_disp_w - s_win_w) / 2), (int16_t) ((s_disp_h - PCE_H) / 2 + y));
    s_core->getDisplay()->put(s_line, (uint32_t) s_win_w);
}
#endif

PCEPico::PCEPico(const Display::Settings &displaySettings) : Core(displaySettings, Pce) {
    s_core = this;
    s_disp_w = displaySettings.displaySize.x;
    s_disp_h = displaySettings.displaySize.y;
    getAudio()->setup(PCE_AUDIO_RATE, PCE_AUDIO_MAX_FRAMES);
    getAudio()->setGain(3.5f);     // about the same loudness as the other cores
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
        printf("PCEPico: could not open %s for writing\r\n", path.c_str());
        return;
    }
    StateFile s{&file, 0};
    const int ret = pce_state_save(state_write, &s);
    printf("PCEPico: %s %s (%lu bytes)\r\n", ret ? "could not save state" : "state saved to",
           path.c_str(), (unsigned long) s.offset);
}

static void load_state(const std::string &path) {
    const Io::File file(path);
    if (!file.isOpen()) return;     // no state yet
    StateFile s{&file, 0};
    const int ret = pce_state_load(state_read, &s);
    printf("PCEPico: %s %s\r\n", ret == 0 ? "state loaded from" : ret == -1
           ? "ignoring state (other rom/version):" : "corrupt state, reset:", path.c_str());
}

// ---- backup RAM (.srm: the 2 KB BRAM, raw) ----
static void load_sram(const std::string &path) {
    const Io::File file(path);
    if (!file.isOpen()) return;
    const int32_t n = file.read(0, pce.sram_size, reinterpret_cast<char *>(pce.sram));
    printf("PCEPico: backup ram loaded from %s (%li bytes)\r\n", path.c_str(), (long) n);
}

static void save_sram(const std::string &path) {
    if (!pce.sram_dirty) return;    // the game never wrote to it
    if (!writeSaveFile(path, pce.sram, pce.sram_size)) {
        printf("PCEPico: could not save backup ram to %s\r\n", path.c_str());
        return;
    }
    pce.sram_dirty = 0;
    printf("PCEPico: backup ram saved to %s\r\n", path.c_str());
}

bool PCEPico::loadRom(const Io::File &file) {
    printf("PCEPico::loadRom: %s\r\n", file.getName().c_str());
    m_romName = file.getName();
    m_sramPath = getSavesPath(Pce) + "/" + Utility::removeExt(Utility::baseName(m_romName)) + ".srm";
    m_savePath = Utility::replace(m_sramPath, ".srm", ".sav");

#ifndef PICO_BUILD
    pce_video_line = on_line;
#endif
    pce_audio_out = on_audio;
    pce_audio_rate = PCE_AUDIO_RATE;
    const auto rom = reinterpret_cast<const uint8_t *>(file.getPtr());
    if (!rom || pce_load(rom, file.getLength())) {
        printf("PCEPico::loadRom: invalid rom\r\n");
        return false;
    }
    printf("PCEPico: %lu KB HuCard\r\n", (unsigned long) (pce.rom_size >> 10));
    // backup ram, then resume where the game was left (both saved by close())
    load_sram(m_sramPath);
    if (resumeState()) load_state(m_savePath);
    setStateHandlers(save_state, load_state);     // in-game menu
    s_save_watch.sync(pce.sram, pce.sram_size);

    getDisplay()->clear();
#ifdef PICO_BUILD
    getDisplay()->flush();
    pce_async = 1;
    s_core1_run = true;
    multicore_reset_core1();
    multicore_launch_core1(core1_main);
    io_flash_set_core1_pause(core1_flash_pause, core1_flash_resume);
#endif
    return true;
}

bool in_ram(PCEPico::loop)() {
    if (!Core::loop()) {
#ifdef PICO_BUILD
        core1_stop();   // before anything writes to flash (config, saves)
#endif
        return false;
    }

    // retropico A -> I, B -> II (SELECT + START quits)
    const uint16_t buttons = getInput()->getButtons();
    uint8_t pad = 0;
    if (buttons & Input::Button::UP) pad |= PCE_UP;
    if (buttons & Input::Button::DOWN) pad |= PCE_DOWN;
    if (buttons & Input::Button::LEFT) pad |= PCE_LEFT;
    if (buttons & Input::Button::RIGHT) pad |= PCE_RIGHT;
    if (buttons & Input::Button::B1) pad |= PCE_I;
    if (buttons & Input::Button::B2) pad |= PCE_II;
    if (buttons & Input::Button::SELECT) pad |= PCE_SELECT;
    if (buttons & Input::Button::START) pad |= PCE_RUN;
    pce_set_pad(pad);

    s_audio_frames = 0;
#ifdef PICO_BUILD
    // auto frameskip: skip the next render once emulation has fallen more than half a frame
    // behind real time; faster frames pay the lag back first
    const int32_t frame_us = 16715;   // 59.83 Hz
    // lag = whole loop period (emulation, audio output, input, ...) against real time: when the
    // core keeps up, play() blocking on the audio output paces the loop and the lag stays ~0.
    // Audio blocks per buffer, so periods come irregularly: allow a frame of credit so they average.
    static uint64_t t_prev;
    const uint64_t t0 = time_us_64();
    if (t_prev) lag_us += (int32_t) (t0 - t_prev) - frame_us;
    // the last frame was skipped (cheap) and still took a whole frame: the audio output paces the
    // loop, the emulation is not behind (lag left over from a pause, loading...): forget it, or it
    // would skip every other frame forever
    if (t_prev && pce.skip_render && (int32_t) (t0 - t_prev) > frame_us * 15 / 16) lag_us = 0;
    t_prev = t0;
    if (lag_us < -frame_us) lag_us = -frame_us;
    if (lag_us > 100000) lag_us = 100000;
    pce.skip_render = frameskip() && lag_us > frame_us / 2 && !pce.skip_render;
    pce_run_frame();
    if (!pce.skip_render) frameDrawn();     // pictures drawn (fps: frames emulated)
#else
    pce_run_frame();
    if (getOverlay()->isVisible()) getOverlay()->onDraw({});
    getDisplay()->flip();
    frameDrawn();
#endif

    // paces the emulation on the audio output (blocks while the output buffers are full)
    // battery save: written a few seconds after the game changed it (not only when quitting)
    if (s_save_watch.poll(pce.sram, pce.sram_size)) save_sram(m_sramPath);

    if (s_audio_frames) {
#ifdef PICO_BUILD
        const uint32_t a0 = time_us_32();
        getAudio()->play(s_audio, s_audio_frames);
        if (time_us_32() - a0 > 1000) lag_us = 0;      // the output was full: ahead of the audio
#else
        getAudio()->play(s_audio, s_audio_frames);
#endif
    }

    return true;
}

void PCEPico::close() {
    printf("PCEPico::close()\r\n");
#ifdef PICO_BUILD
    core1_stop();   // every queued line sent
    io_flash_set_core1_pause(nullptr, nullptr);
#endif
    save_sram(m_sramPath);
    save_state(m_savePath);
}
