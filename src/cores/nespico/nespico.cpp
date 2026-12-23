//
// nespico (NES / Famicom) core for retropico (RP2040, RP2350 and Linux)
//
// Pico: core 0 runs the emulation (6502, PPU, APU); each drawn line (256 indices + RGB565 table) goes
// into a small ring, core 1 converts it to RGB565 and streams it straight to the LCD (direct draw,
// no frame buffer). Lines are cropped to their centre on displays narrower than 256 pixels.
// Linux: lines are converted inline and flipped at the end of the frame.
//

#include "platform.h"
#include "nespico.h"
#include "retropico_osd.h"
#include "retropico_save.h"
#include "retropico_region.h"

extern "C" {
#include "nes.h"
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

#define NES_AUDIO_RATE 32000
#define NES_AUDIO_MAX_FRAMES 1024  // per emulated frame (~534, ~640 for PAL)

static NESPico *s_core;
static SaveWatch s_save_watch;
static int s_disp_w, s_disp_h, s_line_w, s_crop;

static int16_t s_audio[NES_AUDIO_MAX_FRAMES * 2];
static int s_audio_frames;

static void in_ram(on_audio)(const int16_t *lr, int frames) {
    if (s_audio_frames + frames > NES_AUDIO_MAX_FRAMES) frames = NES_AUDIO_MAX_FRAMES - s_audio_frames;
    if (frames <= 0) return;
    memcpy(&s_audio[s_audio_frames * 2], lr, (size_t) frames * 4);
    s_audio_frames += frames;
}

#ifdef PICO_BUILD
// line ring: core 0 -> core 1
#define RING 16
static uint8_t __attribute__((aligned(4))) s_ring_px[RING][NES_W];
static uint8_t s_ring_y[RING];
static uint16_t s_ring_lut[RING][32];
static volatile uint32_t s_head, s_tail;
static volatile bool s_core1_run;
static uint16_t __attribute__((aligned(4))) s_lines[2][NES_W];

// core 0: queue a drawn line (waits while the ring is full)
static void in_ram(on_line)(int y, const uint8_t *px, const uint16_t *lut) {
    while (s_head - s_tail >= RING) __wfe();
    const uint32_t i = s_head % RING;
    memcpy(s_ring_px[i], px, NES_W);
    memcpy(s_ring_lut[i], lut, sizeof(s_ring_lut[0]));
    s_ring_y[i] = (uint8_t) y;
    __dmb();
    s_head = s_head + 1;
    __sev();
}

// core 1: convert queued lines and send them, in order
static void in_ram(core1_main)() {
    Display *display = s_core->getDisplay();
    int buf = 0;
    while (s_core1_run || s_tail != s_head) {
        if (s_tail == s_head) {
            __wfe();
            continue;
        }
        const uint32_t i = s_tail % RING;
        const int y = s_ring_y[i];
        if (y == 0) {
            display->flush();   // previous frame's last line is on the wire
            display->setDisplayBounds((int16_t) ((s_disp_w - s_line_w) / 2), (int16_t) ((s_disp_h - NES_H) / 2),
                                      (int16_t) s_line_w, NES_H);
        }
        const uint16_t *pal = s_ring_lut[i];
        const uint8_t *src = s_ring_px[i] + s_crop;
        uint16_t *dst = s_lines[buf];
        buf ^= 1;
        // the other buffer may still be on the wire
        for (int x = 0; x < s_line_w; x++) dst[x] = pal[src[x]];
        __dmb();
        s_tail = s_tail + 1;
        __sev();
        Osd::line(dst, y, s_line_w);
        display->put(dst, (uint32_t) s_line_w);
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
static uint16_t s_line[NES_W];

static void on_line(int y, const uint8_t *px, const uint16_t *lut) {
    for (int x = 0; x < s_line_w; x++) s_line[x] = lut[px[x + s_crop]];
    s_core->getDisplay()->setCursor((int16_t) ((s_disp_w - s_line_w) / 2), (int16_t) ((s_disp_h - NES_H) / 2 + y));
    s_core->getDisplay()->put(s_line, (uint32_t) s_line_w);
}
#endif

NESPico::NESPico(const Display::Settings &displaySettings) : Core(displaySettings, Nes) {
    s_core = this;
    s_disp_w = displaySettings.displaySize.x;
    s_disp_h = displaySettings.displaySize.y;
    s_line_w = NES_W < s_disp_w ? NES_W : s_disp_w;
    s_crop = (NES_W - s_line_w) / 2;
    getAudio()->setup(NES_AUDIO_RATE, NES_AUDIO_MAX_FRAMES);
    getAudio()->setGain(1.75f);     // about the same loudness as the other cores
}

// ---- battery RAM (.srm: raw bytes, like other emulators) ----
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
        printf("NESPico: could not open %s for writing\r\n", path.c_str());
        return;
    }
    StateFile s{&file, 0};
    const int ret = nes_state_save(state_write, &s);
    printf("NESPico: %s %s (%lu bytes)\r\n", ret ? "could not save state" : "state saved to",
           path.c_str(), (unsigned long) s.offset);
}

static void load_state(const std::string &path) {
    const Io::File file(path);
    if (!file.isOpen()) return;     // no state yet
    StateFile s{&file, 0};
    const int ret = nes_state_load(state_read, &s);
    printf("NESPico: %s %s\r\n", ret == 0 ? "state loaded from" : ret == -1
           ? "ignoring state (other rom/version):" : "corrupt state, reset:", path.c_str());
}

static void load_sram(const std::string &path) {
    if (!nes.battery) return;
    const Io::File file(path);
    if (!file.isOpen()) return;
    const int32_t n = file.read(0, nes.sram_size, reinterpret_cast<char *>(nes.sram));
    printf("NESPico: sram loaded from %s (%li bytes)\r\n", path.c_str(), (long) n);
}

static void save_sram(const std::string &path) {
    if (!nes.battery) return;
    if (!writeSaveFile(path, nes.sram, nes.sram_size)) {
        printf("NESPico: could not save sram to %s\r\n", path.c_str());
        return;
    }
    printf("NESPico: sram saved to %s\r\n", path.c_str());
}

bool NESPico::loadRom(const Io::File &file) {
    printf("NESPico::loadRom: %s\r\n", file.getName().c_str());
    m_romName = file.getName();
    m_sramPath = getSavesPath(Nes) + "/" + Utility::removeExt(Utility::baseName(m_romName)) + ".srm";
    m_savePath = Utility::replace(m_sramPath, ".srm", ".sav");

    nes_video_line = on_line;
    nes_audio_out = on_audio;
    nes_audio_rate = NES_AUDIO_RATE;
    // PAL hint from the file name (iNES 1 headers rarely say)
    nes.pal = isPalName(m_romName);
    const auto rom = reinterpret_cast<const uint8_t *>(file.getPtr());
    const int r = rom ? nes_load(rom, file.getLength()) : -1;
    if (r == -1) {
        printf("NESPico::loadRom: invalid rom\r\n");
        return false;
    }
    printf("NESPico: mapper %d%s, battery %d, %s\r\n", nes.mapper, nes.supported ? "" : " (unsupported)",
           nes.battery, nes.pal ? "PAL" : "NTSC");
    // battery saves, then resume where the game was left (both saved by close())
    load_sram(m_sramPath);
    if (resumeState()) load_state(m_savePath);
    setStateHandlers(save_state, load_state);     // in-game menu
    s_save_watch.sync(nes.battery ? nes.sram : nullptr, nes.sram_size);

    getDisplay()->clear();
#ifdef PICO_BUILD
    getDisplay()->flush();
    s_head = s_tail = 0;
    s_core1_run = true;
    multicore_reset_core1();
    multicore_launch_core1(core1_main);
    io_flash_set_core1_pause(core1_flash_pause, core1_flash_resume);
#endif
    return true;
}

bool in_ram(NESPico::loop)() {
    if (!Core::loop()) {
#ifdef PICO_BUILD
        core1_stop();   // before anything writes to flash (config, saves)
#endif
        return false;
    }

    // retropico A -> NES A, B -> NES B (SELECT + START quits)
    const uint16_t buttons = getInput()->getButtons();
    uint8_t pad = 0;
    if (buttons & Input::Button::UP) pad |= NES_UP;
    if (buttons & Input::Button::DOWN) pad |= NES_DOWN;
    if (buttons & Input::Button::LEFT) pad |= NES_LEFT;
    if (buttons & Input::Button::RIGHT) pad |= NES_RIGHT;
    if (buttons & Input::Button::B1) pad |= NES_A;
    if (buttons & Input::Button::B2) pad |= NES_B;
    if (buttons & Input::Button::SELECT) pad |= NES_SELECT;
    if (buttons & Input::Button::START) pad |= NES_START;
    nes_set_pad(0, pad);

    s_audio_frames = 0;
#ifdef PICO_BUILD
    // auto frameskip: skip the next render once emulation has fallen more than half a frame
    // behind real time; faster frames pay the lag back first
    const int32_t frame_us = nes.pal ? 19997 : 16639;   // 50.01 / 60.10 Hz
    // lag = whole loop period (emulation, audio output, input, ...) against real time: when the
    // core keeps up, play() blocking on the audio output paces the loop and the lag stays ~0.
    // Audio blocks per buffer, so periods come irregularly: allow a frame of credit so they average.
    static uint64_t t_prev;
    const uint64_t t0 = time_us_64();
    if (t_prev) lag_us += (int32_t) (t0 - t_prev) - frame_us;
    // the last frame was skipped (cheap) and still took a whole frame: the audio output paces the
    // loop, the emulation is not behind (lag left over from a pause, loading...): forget it, or it
    // would skip every other frame forever
    if (t_prev && nes.skip_render && (int32_t) (t0 - t_prev) > frame_us * 15 / 16) lag_us = 0;
    t_prev = t0;
    if (lag_us < -frame_us) lag_us = -frame_us;
    if (lag_us > 100000) lag_us = 100000;
    nes.skip_render = frameskip() && lag_us > frame_us / 2 && !nes.skip_render;
    nes_run_frame();
    if (!nes.skip_render) frameDrawn();     // pictures drawn (fps: frames emulated)
#else
    nes_run_frame();
    if (getOverlay()->isVisible()) getOverlay()->onDraw({});
    getDisplay()->flip();
    frameDrawn();
#endif

    // paces the emulation on the audio output (blocks while the output buffers are full)
    // battery save: written a few seconds after the game changed it (not only when quitting)
    if (s_save_watch.poll(nes.battery ? nes.sram : nullptr, nes.sram_size)) save_sram(m_sramPath);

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

void NESPico::close() {
    printf("NESPico::close()\r\n");
#ifdef PICO_BUILD
    core1_stop();   // every queued line sent
    io_flash_set_core1_pause(nullptr, nullptr);
#endif
    save_sram(m_sramPath);
    save_state(m_savePath);
}
