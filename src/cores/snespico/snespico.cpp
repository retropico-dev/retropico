//
// snespico (Super Nintendo) core for retropico (RP2350 and Linux only)
//
// Pico: core 0 runs the emulation (65816, SPC700, DSP); at each visible line the PPU registers
// are snapshotted and the line posted to core 1, which draws it and streams it straight to the
// LCD (direct draw, no frame buffer). 256 pixel lines are cropped to their centre on narrower
// displays. VRAM/CGRAM/OAM writes on core 0 wait until core 1 is idle.
// Linux: lines are drawn inline and flipped at the end of the frame.
//

#include "platform.h"
#include "snespico.h"
#include "retropico_osd.h"
#include "retropico_save.h"

extern "C" {
#include "snes.h"
#include "gsu.h"
#include "ppu.h"
}

#ifdef PICO_BUILD
#include "pico/multicore.h"
#include "hardware/sync.h"
#include "st7789.h"
#endif

using namespace retropico;
using namespace p2d;

#define SNES_AUDIO_RATE 32000       // the DSP's native rate
#define SNES_AUDIO_MAX_FRAMES 1024  // per emulated frame (~534)

static SNESPico *s_core;
static SaveWatch s_save_watch;
static int s_disp_w, s_disp_h, s_line_w, s_crop;

static int16_t s_audio[SNES_AUDIO_MAX_FRAMES * 2];
static int s_audio_frames;

static void in_ram(on_audio)(const int16_t *lr, int frames) {
    if (s_audio_frames + frames > SNES_AUDIO_MAX_FRAMES) frames = SNES_AUDIO_MAX_FRAMES - s_audio_frames;
    if (frames <= 0) return;
    memcpy(&s_audio[s_audio_frames * 2], lr, (size_t) frames * 4);
    s_audio_frames += frames;
}

#ifdef PICO_BUILD
// two-core line pipeline (snespico core/ppu.c): core 0 queues lines and draws queued ones while it
// would otherwise wait; core 1 draws them too and sends finished lines to the display in order
static volatile bool s_core1_run;
static uint16_t __attribute__((aligned(4))) s_lines[2][SN_W];
static int s_buf;

static void in_ram(pipe_wake)() { __sev(); }
static void in_ram(pipe_wait)() { __wfe(); }

// core 1: one drawn line
static void in_ram(on_line)(int y, const uint16_t *px) {
    Display *display = s_core->getDisplay();
    if (y == 0) {
        display->flush();   // previous frame's last line is on the wire
        display->setDisplayBounds((int16_t) ((s_disp_w - s_line_w) / 2), (int16_t) ((s_disp_h - SN_H) / 2),
                                  (int16_t) s_line_w, SN_H);
    }
    uint16_t *dst = s_lines[s_buf];
    s_buf ^= 1;
    // the other buffer may still be on the wire; word copy (memcpy lives in flash)
    const auto *src = reinterpret_cast<const uint32_t *>(px + s_crop);
    auto *d = reinterpret_cast<uint32_t *>(dst);
    for (int i = 0; i < s_line_w / 2; i++) d[i] = src[i];
    Osd::line(dst, y, s_line_w);
    display->put(dst, (uint32_t) s_line_w);
}

// Super FX: core 1 runs GSU slices between lines and while a line waits for the LCD DMA (the
// spin lock keeps it to one core, should core 0 push a line)
static spin_lock_t *s_gsu_lock;

static void in_ram(lcd_idle)() {
    if (!spin_try_lock_unsafe(s_gsu_lock)) return;
    gsu_async_step_n(256);
    spin_unlock_unsafe(s_gsu_lock);
}

static int in_ram(gsu_slice)() {
    if (!spin_try_lock_unsafe(s_gsu_lock)) return 0;
    const int r = gsu_async_step();
    spin_unlock_unsafe(s_gsu_lock);
    return r;
}

static void in_ram(core1_main)() {
    // core 1 renders lines; with a Super FX cartridge it also runs the GSU when no line waits
    // (and stays awake: a GSU start sends no event). Stops between slices: states stay consistent.
    while (s_core1_run) {
        if (!ppu_pipe_step() && !gsu_slice() && !sn.superfx) __wfe();
    }
    s_core->getDisplay()->flush();
    s_core1_run = true;     // acknowledge the stop
    while (true) __wfe();
}

static void core1_stop() {
    if (!s_core1_run) return;
    ppu_pipe_flush();       // every queued line drawn and sent
    s_core1_run = false;
    __sev();
    while (!s_core1_run) tight_loop_contents();
    multicore_reset_core1();
    s_core1_run = false;
}

// flash writes (saves, config, "flash:" files) stop XIP: core 1 is stopped around them and
// restarted where it was (the line queue is kept)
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
static void on_line(int y, const uint16_t *px) {
    s_core->getDisplay()->setCursor((int16_t) ((s_disp_w - s_line_w) / 2), (int16_t) ((s_disp_h - SN_H) / 2 + y));
    s_core->getDisplay()->put(px + s_crop, (uint32_t) s_line_w);
}
#endif

SNESPico::SNESPico(const Display::Settings &displaySettings) : Core(displaySettings, Snes) {
    s_core = this;
    s_disp_w = displaySettings.displaySize.x;
    s_disp_h = displaySettings.displaySize.y;
    s_line_w = SN_W < s_disp_w ? SN_W : s_disp_w;
    s_crop = (SN_W - s_line_w) / 2;
    // 4 output buffers of 384 frames (48 ms queued; play() splits each emulated frame's ~534):
    // the pool stays at 6 KB, leaving room for a Super FX cartridge's 32 KB of RAM
    getAudio()->setup(SNES_AUDIO_RATE, 384);
}

// ---- battery SRAM (.srm: raw bytes, like other emulators) ----
// ---- save states: streamed block by block from/to the file (no ~270 KB buffer) ----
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
        printf("SNESPico: could not open %s for writing\r\n", path.c_str());
        return;
    }
    StateFile s{&file, 0};
    const int ret = sn_state_save(state_write, &s);
    printf("SNESPico: %s %s (%lu bytes)\r\n", ret ? "could not save state" : "state saved to",
           path.c_str(), (unsigned long) s.offset);
}

static void load_state(const std::string &path) {
    const Io::File file(path);
    if (!file.isOpen()) return;     // no state yet
    StateFile s{&file, 0};
    const int ret = sn_state_load(state_read, &s);
    printf("SNESPico: %s %s\r\n", ret == 0 ? "state loaded from" : ret == -1
           ? "ignoring state (other rom/version):" : "corrupt state, reset:", path.c_str());
}

static void load_sram(const std::string &path) {
    if (!sn.sram_size) return;
    const Io::File file(path);
    if (!file.isOpen()) return;
    const int32_t n = file.read(0, sn.sram_size, reinterpret_cast<char *>(sn.sram));
    printf("SNESPico: sram loaded from %s (%li bytes)\r\n", path.c_str(), (long) n);
}

static void save_sram(const std::string &path) {
    if (!sn.sram_size) return;
    if (!writeSaveFile(path, sn.sram, sn.sram_size)) {
        printf("SNESPico: could not save sram to %s\r\n", path.c_str());
        return;
    }
    printf("SNESPico: sram saved to %s\r\n", path.c_str());
}

bool SNESPico::loadRom(const Io::File &file) {
    printf("SNESPico::loadRom: %s\r\n", file.getName().c_str());
    m_romName = file.getName();
    m_sramPath = getSavesPath(Snes) + "/" + Utility::removeExt(Utility::baseName(m_romName)) + ".srm";
    m_savePath = Utility::replace(m_sramPath, ".srm", ".sav");

    sn_video_line = on_line;
    sn_audio_out = on_audio;
#ifdef PICO_BUILD
    ppu_pipe_start(pipe_wake, pipe_wait);
#endif
    const auto rom = reinterpret_cast<const uint8_t *>(file.getPtr());
#ifdef PICO_BUILD
    sn_gsu_async = 1;   // a Super FX runs on core 1
    if (!s_gsu_lock) s_gsu_lock = spin_lock_init((uint) spin_lock_claim_unused(true));
#endif
    if (!rom || sn_load(rom, file.getLength()) < 0) {
        printf("SNESPico::loadRom: invalid rom\r\n");
        return false;
    }
#ifdef PICO_BUILD
    if (sn.superfx) st7789_idle = lcd_idle;
#endif
    printf("SNESPico: '%s' %s, %lu KB, sram %lu bytes, %s\r\n", sn.title, sn.hirom ? "HiROM" : "LoROM",
           (unsigned long) (sn.rom_size >> 10), (unsigned long) sn.sram_size, sn.pal ? "PAL" : "NTSC");
    // battery saves, then resume where the game was left (both saved by close(); the state holds
    // the SRAM too, so they agree)
    load_sram(m_sramPath);
    if (resumeState()) load_state(m_savePath);
    s_save_watch.sync(sn.sram, sn.sram_size);

    getDisplay()->clear();
#ifdef PICO_BUILD
    getDisplay()->flush();
    s_core1_run = true;
    multicore_reset_core1();
    multicore_launch_core1(core1_main);
    io_flash_set_core1_pause(core1_flash_pause, core1_flash_resume);
#endif
    return true;
}

bool in_ram(SNESPico::loop)() {
    if (!Core::loop()) {
#ifdef PICO_BUILD
        core1_stop();   // before anything writes to flash (config, saves)
#endif
        return false;
    }

    // retropico A -> SNES B, B -> SNES Y, SELECT -> SNES A (SELECT + START quits)
    const uint16_t buttons = getInput()->getButtons();
    uint16_t pad = 0;
    if (buttons & Input::Button::UP) pad |= SN_UP;
    if (buttons & Input::Button::DOWN) pad |= SN_DOWN;
    if (buttons & Input::Button::LEFT) pad |= SN_LEFT;
    if (buttons & Input::Button::RIGHT) pad |= SN_RIGHT;
    if (buttons & Input::Button::B1) pad |= SN_B;
    if (buttons & Input::Button::B2) pad |= SN_Y;
    if (buttons & Input::Button::SELECT) pad |= SN_A;
    if (buttons & Input::Button::START) pad |= SN_START;
    sn_set_pad(0, pad);

    s_audio_frames = 0;
#ifdef PICO_BUILD
    // auto frameskip: skip the next render only once emulation has fallen more than half a frame
    // behind real time; frames faster than real time pay the lag back first (the audio buffer
    // absorbs short slow stretches)
    static int32_t lag_us;
    const int32_t frame_us = sn.pal ? 19997 : 16639;   // 50.01 / 60.10 Hz
    // lag = whole loop period (emulation, audio output, input, ...) against real time: when the
    // core keeps up, play() blocking on the audio output paces the loop and the lag stays ~0.
    // Audio blocks per buffer, so periods come irregularly: allow a frame of credit so they average.
    static uint64_t t_prev;
    const uint64_t t0 = time_us_64();
    if (t_prev) lag_us += (int32_t) (t0 - t_prev) - frame_us;
    t_prev = t0;
    if (lag_us < -frame_us) lag_us = -frame_us;
    if (lag_us > 100000) lag_us = 100000;
    // a Super FX more than half a frame behind the CPU: skip drawing (up to 3 frames in a row)
    // so core 1 runs the GSU instead
    static int gsu_skips;
    if (sn.superfx && gsu.g && (int32_t) (gsu_cpu_clk - gsu.clk) > 178000 && gsu_skips < 3) {
        sn.skip_render = 1;
        gsu_skips++;
    } else {
        sn.skip_render = lag_us > frame_us / 2 && !sn.skip_render;
        gsu_skips = sn.skip_render;
    }
    sn_run_frame();
    if (!sn.skip_render) frameDrawn();      // pictures drawn (fps: frames emulated)
#else
    sn_run_frame();
    if (getOverlay()->isVisible()) getOverlay()->onDraw({});
    getDisplay()->flip();
    frameDrawn();
#endif

    // paces the emulation on the audio output (blocks while the output buffers are full)
    // battery save: written a few seconds after the game changed it (not only when quitting)
    if (s_save_watch.poll(sn.sram, sn.sram_size)) save_sram(m_sramPath);

    if (s_audio_frames) getAudio()->play(s_audio, s_audio_frames);

    return true;
}

void SNESPico::close() {
    printf("SNESPico::close()\r\n");
#ifdef PICO_BUILD
    core1_stop();   // every queued line drawn: the state is complete
    io_flash_set_core1_pause(nullptr, nullptr);
#endif
    save_sram(m_sramPath);
    save_state(m_savePath);
}
