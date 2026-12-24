//
// snespico (Super Nintendo) core for retropico
//
// RP2040: the core's small build (SN_SMALL): no Super FX nor S-DD1, and games that fill the console's
// 128 KB of work RAM don't fit (the core pages it, in the memory left here).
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
#ifndef SN_SMALL
#include "gsu.h"
#endif
#include "ppu.h"
}

#ifdef PICO_BUILD
// emulation behind real time (us), for the auto frameskip. Reset whenever the audio output was full:
// emulation is then ahead of the audio, the clock that matters. Without that, time lost while the
// audio ran dry (a heavy stretch) was never paid back, and the core kept skipping every other frame.
static int32_t lag_us;
#endif
#ifdef PICO_BUILD
#include "hardware/clocks.h"
#include "pico/multicore.h"
#include "hardware/sync.h"
#include "st7789.h"
#include <malloc.h>
#include <unistd.h>
#endif

using namespace retropico;
using namespace p2d;

#define SNES_AUDIO_RATE 32000       // the DSP's native rate
#define SNES_AUDIO_MAX_FRAMES 1024  // per emulated frame (~534)

static SNESPico *s_core;
static SaveWatch s_save_watch;
static int s_disp_w, s_disp_h, s_line_w, s_crop;

#ifndef SN_SMALL
// "WIDE" screen mode: the picture stretched to a 320 px wide screen (RP2350: the RP2040 has neither the
// core 1 time nor, at 70 MHz, the LCD time for it)
#define SNES_WIDE_W 320
static bool s_wide;

// average of two pairs of RGB565 pixels
static inline uint32_t avg2(uint32_t a, uint32_t b) { return (a & b) + (((a ^ b) & 0xf7def7deu) >> 1); }

// 256 -> 320: 4 pixels (a b c d) become 5, each the average of what it covers: a, (a+3b)/4, (b+c)/2,
// (3c+d)/4, d. Every pixel gets the same width, so scrolling doesn't shimmer.
static void in_ram(widen)(uint16_t *dst, const uint16_t *src) {
    const auto *s = reinterpret_cast<const uint32_t *>(src);
    for (int i = 0; i < SN_W / 4; i++, s += 2, dst += 5) {
        const uint32_t ba = s[0], dc = s[1];
        const uint32_t cb = ba >> 16 | dc << 16, da = (ba & 0xffffu) | (dc & 0xffff0000u);
        const uint32_t m = avg2(avg2(cb, da), cb);
        dst[0] = (uint16_t) ba;
        dst[1] = (uint16_t) m;
        dst[2] = (uint16_t) avg2(cb & 0xffffu, cb >> 16);
        dst[3] = (uint16_t) (m >> 16);
        dst[4] = (uint16_t) (dc >> 16);
    }
}
#endif

static bool can_widen() {
#ifdef SN_SMALL
    return false;
#else
    return s_disp_w >= SNES_WIDE_W;
#endif
}

static void set_screen([[maybe_unused]] bool wide) {
    s_line_w = SN_W < s_disp_w ? SN_W : s_disp_w;
    s_crop = (SN_W - s_line_w) / 2;
#ifndef SN_SMALL
    s_wide = wide && can_widen();
    if (s_wide) s_line_w = SNES_WIDE_W;
#endif
}

#ifdef SN_SMALL
// no buffer for the frame's sound: straight to the audio output, which paces the emulation (it waits
// there while the output is full)
static uint32_t s_audio_wait_us;

static void on_audio(const int16_t *lr, int frames) {
#ifdef PICO_BUILD
    const uint32_t t = time_us_32();
    // while the output is full: the core's housekeeping (which gives memory back), a little at a time
    Audio *audio = s_core->getAudio();
    int done = audio->playSome(lr, frames);
    while (done < frames && sn_mem_idle()) done += audio->playSome(lr + done * 2, frames - done);
    if (done < frames) audio->play(lr + done * 2, frames - done);
    s_audio_wait_us += time_us_32() - t;
#else
    s_core->getAudio()->play(lr, frames);
#endif
}
#else
static int16_t s_audio[SNES_AUDIO_MAX_FRAMES * 2];
static int s_audio_frames;

static void in_ram(on_audio)(const int16_t *lr, int frames) {
    if (s_audio_frames + frames > SNES_AUDIO_MAX_FRAMES) frames = SNES_AUDIO_MAX_FRAMES - s_audio_frames;
    if (frames <= 0) return;
    memcpy(&s_audio[s_audio_frames * 2], lr, (size_t) frames * 4);
    s_audio_frames += frames;
}
#endif

#ifdef PICO_BUILD
// two-core line pipeline (snespico core/ppu.c): core 0 queues lines and draws queued ones while it
// would otherwise wait; core 1 draws them too and sends finished lines to the display in order
static volatile bool s_core1_run;
#ifndef SN_SMALL
static uint16_t __attribute__((aligned(4))) s_lines[2][SNES_WIDE_W];
static int s_buf;
#endif

// core 1: one drawn line
static void in_ram(on_line)(int y, const uint16_t *px) {
    Display *display = s_core->getDisplay();
    if (y == 0) {
        display->flush();   // previous frame's last line is on the wire
        display->setDisplayBounds((int16_t) ((s_disp_w - s_line_w) / 2), (int16_t) ((s_disp_h - SN_H) / 2),
                                  (int16_t) s_line_w, SN_H);
    }
#ifdef SN_SMALL
    // the core draws in two buffers in turn: sent from there
    auto *dst = const_cast<uint16_t *>(px) + s_crop;
#else
    uint16_t *dst = s_lines[s_buf];
    s_buf ^= 1;
    // the other buffer may still be on the wire; word copy (memcpy lives in flash)
    if (s_wide) {
        widen(dst, px);
    } else {
        const auto *src = reinterpret_cast<const uint32_t *>(px + s_crop);
        auto *d = reinterpret_cast<uint32_t *>(dst);
        for (int i = 0; i < s_line_w / 2; i++) d[i] = src[i];
    }
#endif
    Osd::line(dst, y, s_line_w);
    display->put(dst, (uint32_t) s_line_w);
}

#ifndef SN_SMALL
// Super FX: core 1 runs GSU slices between lines and while a line waits for the LCD DMA (the
// spin lock keeps it to one core, should core 0 push a line)
static spin_lock_t *s_gsu_lock;


// Super FX time per core, core 0's waits for core 1 and its emulation time, for the stats line (us)
static volatile uint32_t s_gsu_us[2];
static uint32_t s_wait_us, s_emu_us;

static int in_ram(gsu_slice_n)(int32_t clocks) {
    if (!spin_try_lock_unsafe(s_gsu_lock)) return 0;
    const uint32_t t = time_us_32();
    const int r = gsu_async_step_n(clocks);
    if (r) s_gsu_us[get_core_num()] += time_us_32() - t;
    spin_unlock_unsafe(s_gsu_lock);
    return r;
}

// core 1: short slices (~15 us), so that queued lines are drawn and sent without delay. The Super FX
// only runs on core 1: core 0 (CPU + sound) has no time to spare, any GSU work there made the audio
// crackle.
static int in_ram(gsu_slice)() { return gsu_slice_n(512); }

// core 1, while a line waits for the LCD DMA
static void in_ram(lcd_idle)() { gsu_slice_n(256); }


// The CPU looks at the Super FX (or a line ends with its IRQ enabled) and core 1 hasn't brought it to
// the CPU's time yet: wait for it. Without this the game sees a slower chip than the real one, misses
// its own deadline and runs in slow motion, at 60 fps: a wait loop goes through emulated time several
// times faster than real time. Core 0 draws queued lines meanwhile, and core 1 puts the Super FX
// first. The wait is limited to the time the frame can spare, so that the audio never runs dry.
static volatile bool s_gsu_wait;
static uint32_t s_frame_t;              // start of this frame (us)
static int32_t s_frame_spare;           // time it may take at most, less what the rest of it needs
static uint32_t s_gsu_wait_us, s_gsu_gave_up;
static uint32_t s_frame_wait_us;        // waited in this frame
static int32_t s_core0_us = 14000;      // emulation of a frame, these waits not included (measured, averaged)

static inline bool gsu_behind() {
    return __atomic_load_n(&gsu.g, __ATOMIC_ACQUIRE) &&
           (int32_t) (gsu_cpu_clk - __atomic_load_n(&gsu.clk, __ATOMIC_ACQUIRE)) > 0;
}

static void in_ram(gsu_catch_up)() {
    sn_gsu_late = 0;
    if (!gsu_behind() || !s_core1_run) return;
    const uint32_t t = time_us_32();
    const int32_t spare = s_frame_spare + s_core0_us * (int32_t) sn.line / (int32_t) sn.lines;
    if ((int32_t) (t - s_frame_t) > spare) {
        s_gsu_gave_up++;
        sn_gsu_late = 1;
        return;
    }
    s_gsu_wait = true;
    while (gsu_behind() && (int32_t) (time_us_32() - s_frame_t) <= spare)
        if (!ppu_pipe_help()) tight_loop_contents();
    s_gsu_wait = false;
    sn_gsu_late = gsu_behind();
    const uint32_t w = time_us_32() - t;
    s_gsu_wait_us += w;
    s_frame_wait_us += w;
}
#endif

static void in_ram(pipe_wake)() { __sev(); }

#ifdef SN_SMALL
static void in_ram(pipe_wait)() { __wfe(); }
#else
static void in_ram(pipe_wait)() {
    const uint32_t t = time_us_32();
    __wfe();
    s_wait_us += time_us_32() - t;
}
#endif

#ifdef SN_SMALL
static void in_ram(core1_main)() {
    while (s_core1_run) if (!ppu_pipe_step()) __wfe();
    s_core->getDisplay()->flush();
    s_core1_run = true;     // acknowledge the stop
    while (true) __wfe();
}

// the memory left goes to the core's pages of work RAM and sound RAM, but for what the rest of the
// program needs while a game runs (files, menu)
#define SNES_HEAP_RESERVE (9 * 1024)
extern "C" char __StackLimit;       // the end of the heap

static void *alloc_pages(int *pages) {
    const int left = (int) (&__StackLimit - (char *) sbrk(0)) + (int) mallinfo().keepcost;
    int n = (left - SNES_HEAP_RESERVE) / 256;
    if (n > 480 + 256) n = 480 + 256;       // all of it
    printf("SNESPico: %i pages of 256 bytes for the console's memory (%i KB)\r\n", n < 0 ? 0 : n, n / 4);
    if (n < 64) return nullptr;
    *pages = n;
    return malloc((size_t) n * 256);
}
#else
// core 1's cycle counter (DWT): the renderer's stage breakdown in the Super FX stats
[[maybe_unused]] static uint32_t in_ram(core1_cycles)() { return *(volatile uint32_t *) 0xE0001004; }
static volatile uint32_t s_line_us;     // core 1: drawing and sending lines

static void in_ram(core1_main)() {
    // core 1 renders lines; with a Super FX cartridge it also runs the GSU when no line waits
    // (and stays awake: a GSU start sends no event). Stops between slices: states stay consistent.
#ifdef RETROPICO_SNES_STATS
    if (sn.superfx) {
        *(volatile uint32_t *) 0xE000EDFC |= 1u << 24;     // DEMCR.TRCENA
        *(volatile uint32_t *) 0xE0001004 = 0;             // DWT_CYCCNT
        *(volatile uint32_t *) 0xE0001000 |= 1;            // DWT_CTRL.CYCCNTENA
        ppu_clock = core1_cycles;
    }
#endif
    while (s_core1_run) {
        const uint32_t t = time_us_32();
        if (s_gsu_wait) {       // core 0 waits for the Super FX (and draws): only send its lines
            gsu_slice();
            ppu_pipe_send();
        } else if (ppu_pipe_step()) {
            if (sn.superfx) s_line_us += time_us_32() - t;
        } else if (!gsu_slice() && !sn.superfx) __wfe();
    }
    ppu_clock = nullptr;
    s_core->getDisplay()->flush();
    s_core1_run = true;     // acknowledge the stop
    while (true) __wfe();
}
#endif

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
#ifndef SN_SMALL
    if (s_wide) {
        static uint16_t line[SNES_WIDE_W];
        widen(line, px);
        s_core->getDisplay()->put(line, (uint32_t) s_line_w);
        return;
    }
#endif
    s_core->getDisplay()->put(px + s_crop, (uint32_t) s_line_w);
}
#endif

SNESPico::SNESPico(const Display::Settings &displaySettings) : Core(displaySettings, Snes) {
    s_core = this;
    s_disp_w = displaySettings.displaySize.x;
    s_disp_h = displaySettings.displaySize.y;
    set_screen(p_config->getSnesWide());
#ifdef SN_SMALL
    getAudio()->setup(SNES_AUDIO_RATE, 256, 2, 6);  // 6 KB, 48 ms
#else
    // 56 ms (7 KB): margin once a busy game (Yoshi's Island) runs both cores near full, and still leaves
    // room for a Super FX cartridge's 32 KB of RAM
    getAudio()->setup(SNES_AUDIO_RATE, 256, 2, 7);
#endif
    getAudio()->setGain(1.5f);     // about the same loudness as the other cores
}

// in-game menu, "SCREEN" (core 1 stopped, screen cleared after)
const char *SNESPico::screenMode() const {
    if (!can_widen()) return nullptr;
    return p_config->getSnesWide() ? "WIDE" : "NORMAL";
}

void SNESPico::nextScreenMode() {
    p_config->setSnesWide(!p_config->getSnesWide());
    set_screen(p_config->getSnesWide());
}

// ---- battery SRAM (.srm: raw bytes, like other emulators) ----
// ---- save states: streamed block by block from/to the file (no ~270 KB buffer) ----
static bool save_state(const std::string &path) { return saveStateFile("SNESPico", path, sn_state_save); }

static bool load_state(const std::string &path) { return loadStateFile("SNESPico", path, sn_state_load) == 0; }

static void load_sram(const std::string &path) {
    if (!sn.sram_size) return;
    const Io::File file(path);
    if (!file.isOpen()) return;
    const int32_t n = file.read(0, sn.sram_size, reinterpret_cast<char *>(sn.sram));
    printf("SNESPico: sram loaded from %s (%li bytes)\r\n", path.c_str(), (long) n);
}

static bool save_sram(const std::string &path) {
    if (!sn.sram_size) return true;
    if (!writeSaveFile(path, sn.sram, sn.sram_size)) {
        printf("SNESPico: could not save sram to %s\r\n", path.c_str());
        return false;
    }
    printf("SNESPico: sram saved to %s\r\n", path.c_str());
    return true;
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
#if defined(PICO_BUILD) && defined(SN_SMALL)
    sn_pool_alloc = alloc_pages;
#endif
#if defined(PICO_BUILD) && !defined(SN_SMALL)
    sn_gsu_async = 1;   // a Super FX runs on core 1
    // GSU runs ahead on core 1 when it can; core 0 waits for it within limits (gsu_catch_up)
#ifdef GPIO_PIN_PSRAM_CS
    // a Super FX cartridge's RAM in SRAM: malloc() keeps a reserve and would put it in PSRAM, where
    // every GSU pixel and RAM access goes over QSPI through the cache the cartridge ROM uses
    sn_fast_alloc = smalloc;
#endif
    if (!s_gsu_lock) s_gsu_lock = spin_lock_init((uint) spin_lock_claim_unused(true));
#endif
    const int ret = rom ? sn_load(rom, file.getLength()) : -1;
    if (ret < 0) {
        m_error = ret == -2 ? "THIS GAME'S CHIP NEEDS AN RP2350" : ret == -3 ? "NOT ENOUGH MEMORY FOR THIS GAME" : "";
        printf("SNESPico::loadRom: could not load the rom (%i) %s\r\n", ret, m_error.c_str());
        return false;
    }
#if defined(PICO_BUILD) && !defined(SN_SMALL)
    if (sn.superfx) st7789_idle = lcd_idle;
    sn_gsu_catch_up = sn.superfx ? gsu_catch_up : nullptr;
#ifdef RETROPICO_SNES_STATS
    if (sn.superfx) {
        // core 0's own cycle counter (DWT is per core): the emulation breakdown in the Super FX stats
        *(volatile uint32_t *) 0xE000EDFC |= 1u << 24;     // DEMCR.TRCENA
        *(volatile uint32_t *) 0xE0001000 |= 1;            // DWT_CTRL.CYCCNTENA
        sn_prof_clock = core1_cycles;                      // same register, read on core 0
    }
#endif
#endif
    printf("SNESPico: '%s' %s, %lu KB, sram %lu bytes, %s\r\n", sn.title, sn.hirom ? "HiROM" : "LoROM",
           (unsigned long) (sn.rom_size >> 10), (unsigned long) sn.sram_size, sn.pal ? "PAL" : "NTSC");
    // battery saves, then resume where the game was left (both saved by close(); the state holds
    // the SRAM too, so they agree)
    load_sram(m_sramPath);
    if (resumeState()) load_state(m_savePath);
    setMenuHandlers(save_state, load_state, sn_reset);    // in-game menu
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

#ifdef SN_SMALL
    if (sn_mem_full) {
        // the game filled more memory than there is here: it can't go on, and its state is worthless
        printf("SNESPico: out of memory pages\r\n");
#ifdef PICO_BUILD
        core1_stop();
#endif
        getOverlay()->getInfoBox()->show("NOT ENOUGH MEMORY FOR THIS GAME", 1000 * 4, this);
        return false;
    }
    s_audio_wait_us = 0;
#else
    s_audio_frames = 0;
#endif
#ifdef PICO_BUILD
    // auto frameskip: skip the next render only once emulation has fallen more than half a frame
    // behind real time; frames faster than real time pay the lag back first (the audio buffer
    // absorbs short slow stretches)
    const int32_t frame_us = sn.pal ? 19997 : 16639;   // 50.01 / 60.10 Hz
    // lag = whole loop period (emulation, audio output, input, ...) against real time: when the
    // core keeps up, play() blocking on the audio output paces the loop and the lag stays ~0.
    // Audio blocks per buffer, so periods come irregularly: allow a frame of credit so they average.
    static uint64_t t_prev;
    const uint64_t t0 = time_us_64();
    if (t_prev) lag_us += (int32_t) (t0 - t_prev) - frame_us;
    // the last frame was skipped (cheap) and still took a whole frame: the audio output paces the
    // loop, the emulation is not behind (lag left over from a pause, loading...): forget it, or it
    // would skip every other frame forever
    if (t_prev && sn.skip_render && (int32_t) (t0 - t_prev) > frame_us * 15 / 16) lag_us = 0;
    t_prev = t0;
    if (lag_us < -frame_us) lag_us = -frame_us;
    if (lag_us > 100000) lag_us = 100000;
    // skip drawing (up to 3 frames in a row) when:
    // - a Super FX is more than half a frame behind the CPU, so core 1 runs the GSU instead;
    // - emulation is more than half a frame behind real time: one skip, then more in a row only
    //   while the lag stays above 1.5 frames. Skipping every other frame at most was not always
    //   enough: the audio queue (~50 ms) then drained and the output crackled.
    static int skips;
#ifdef SN_SMALL
    constexpr bool gsu_late = false;
#else
    const bool gsu_late = sn.superfx && gsu.g && (int32_t) (gsu_cpu_clk - gsu.clk) > 178000;
#endif
    const bool late = skips ? lag_us > frame_us * 3 / 2 : lag_us > frame_us / 2;
    // a lagging Super FX: skip every other picture at most (core 1 then has a frame for it alone);
    // lagging emulation (audio): up to 3 in a row
    sn.skip_render = frameskip() && ((gsu_late && skips < 1) || (late && skips < 3));
    skips = sn.skip_render ? skips + 1 : 0;
#ifdef SN_SMALL
    sn_run_frame();
    if (s_audio_wait_us > 1000) lag_us = 0;     // the output was full: ahead of the audio
#else
    const uint32_t e0 = time_us_32();
    // time for Super FX waits: up to real time plus 4 ms (the audio queue holds ~70 ms), less any lag
    s_frame_t = e0;
    s_frame_spare = frame_us + 4000 - s_core0_us - (lag_us > 0 ? lag_us : 0);
    sn_run_frame();
    const uint32_t emu = time_us_32() - e0;
    s_emu_us += emu;
    s_core0_us += ((int32_t) (emu - s_frame_wait_us) - s_core0_us) / 8;
    if (s_core0_us > frame_us) s_core0_us = frame_us;
    s_frame_wait_us = 0;
#endif
    if (!sn.skip_render) frameDrawn();      // pictures drawn (fps: frames emulated)
#else
    sn_run_frame();
    if (getOverlay()->isVisible()) getOverlay()->onDraw({});
    getDisplay()->flip();
    frameDrawn();
#endif

    // paces the emulation on the audio output (blocks while the output buffers are full)
    // battery save: written a few seconds after the game changed it (not only when quitting)
    if (s_save_watch.poll(sn.sram, sn.sram_size)) s_save_watch.done(save_sram(m_sramPath));

#ifndef SN_SMALL
    if (s_audio_frames) {
#ifdef PICO_BUILD
        if (sn.superfx) {
            // core 0's spare time (the audio output is full) runs the Super FX instead of waiting
            const uint32_t a0 = time_us_32();
            int done = 0;
            while (done < s_audio_frames) {
                done += getAudio()->playSome(s_audio + done * 2, s_audio_frames - done);
                if (done < s_audio_frames && !gsu_slice_n(2048)) tight_loop_contents();
            }
            if (time_us_32() - a0 > 1000) lag_us = 0;  // the output was full: ahead of the audio
        } else {
            const uint32_t a0 = time_us_32();
            getAudio()->play(s_audio, s_audio_frames);
            if (time_us_32() - a0 > 1000) lag_us = 0;
        }
#else
        getAudio()->play(s_audio, s_audio_frames);
#endif
    }
#endif
#if defined(PICO_BUILD) && defined(RETROPICO_SNES_STATS) && !defined(SN_SMALL)
    if (sn.superfx) {
        static int frames, drawn;
        drawn += !sn.skip_render;
        if (++frames == 120) {
            printf("SNESPico: super fx ms/frame: core 1 %.2f, core 0 %.2f; %ld us behind the cpu | core 0 "
                   "emulation %.2f ms/frame (waits for core 1 %.2f)\r\n",
                   s_gsu_us[1] / 1000.0f / frames, s_gsu_us[0] / 1000.0f / frames,
                   gsu.g ? (long) ((int32_t) (gsu_cpu_clk - gsu.clk) / 21) : 0L,
                   s_emu_us / 1000.0f / frames, s_wait_us / 1000.0f / frames);
            // gave up: the game saw a slower Super FX than the real one (slow motion)
            printf("SNESPico: super fx waits %.2f ms/frame, gave up %lu times\r\n",
                   s_gsu_wait_us / 1000.0f / frames, (unsigned long) s_gsu_gave_up);
            s_gsu_wait_us = s_gsu_gave_up = 0;
            if (drawn) {
                const float k = 1000.0f / (float) clock_get_hz(clk_sys) / (float) drawn;
                printf("SNESPico: per drawn frame: core 1 lines %.2f ms (setup+windows %.2f, BGs %.2f, sprites %.2f, "
                       "output %.2f); core 0 drew %lu lines\r\n", s_line_us / 1000.0f / drawn,
                       ppu_prof[0] * k, ppu_prof[1] * k, ppu_prof[2] * k, ppu_prof[3] * k,
                       (unsigned long) (ppu_pipe_helped / drawn));
            }
            {
                const float k0 = 1000.0f / (float) clock_get_hz(clk_sys) / (float) frames;
                printf("SNESPico: core 0 ms/frame: cpu %.2f, sound %.2f, lines (posting, blocked, drawing) %.2f, "
                       "other %.2f\r\n", sn_prof[0] * k0, sn_prof[1] * k0, sn_prof[2] * k0, sn_prof[3] * k0);
                sn_prof[0] = sn_prof[1] = sn_prof[2] = sn_prof[3] = 0;
            }
            ppu_prof[0] = ppu_prof[1] = ppu_prof[2] = ppu_prof[3] = 0;
            ppu_pipe_helped = 0;
            s_line_us = 0;
            drawn = 0;
            s_gsu_us[0] = s_gsu_us[1] = 0;
            s_emu_us = s_wait_us = 0;
            frames = 0;
        }
    }
#endif

    return true;
}

void SNESPico::close() {
    printf("SNESPico::close()\r\n");
#ifdef PICO_BUILD
    core1_stop();   // every queued line drawn: the state is complete
    io_flash_set_core1_pause(nullptr, nullptr);
#endif
#ifdef SN_SMALL
    if (sn_mem_full) return;    // keep the last good saves
#endif
    save_sram(m_sramPath);
    save_state(m_savePath);
}
