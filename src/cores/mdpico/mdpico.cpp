//
// mdpico (Mega Drive / Genesis) core for retropico
//
// Pico: core 0 runs the emulation (68000, Z80, sound), core 1 renders the lines it queues
// and streams them straight to the LCD (direct draw, no frame buffer). The 320 pixel lines
// are cropped to their centre on narrower displays.
// Linux: lines are rendered inline and flipped at the end of the frame.
//

#include "platform.h"
#include "mdpico.h"
#include "retropico_osd.h"
#include "retropico_save.h"

extern "C" {
#include "md.h"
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

#if defined(PICO_RP2040) && PICO_RP2040
#define MD_AUDIO_RATE 32000         // the core synthesizes at 26.6 kHz there
#define MD_AUDIO_MAX_FRAMES 704     // per emulated frame (~534, 640 in PAL games)
#else
#define MD_AUDIO_RATE 48000
#define MD_AUDIO_MAX_FRAMES 1024    // per emulated frame (~800 at 48 kHz)
#endif

static MDPico *s_core;
static SaveWatch s_save_watch;
static int s_disp_w, s_disp_h;

// audio: the core produces a few samples per line, played once per frame
static int16_t s_audio[MD_AUDIO_MAX_FRAMES * 2];
static int s_audio_frames;

static void in_ram(on_samples)(const int16_t *lr, int frames) {
    if (s_audio_frames + frames > MD_AUDIO_MAX_FRAMES) frames = MD_AUDIO_MAX_FRAMES - s_audio_frames;
    if (frames <= 0) return;
    memcpy(&s_audio[s_audio_frames * 2], lr, (size_t) frames * 4);
    s_audio_frames += frames;
}

// visible part of a line: the centre of the line on narrower displays
static inline void line_window(int width, int *crop, int *w) {
    *w = width < s_disp_w ? width : s_disp_w;
    *crop = (width - *w) / 2;
}

#ifdef PICO_BUILD
// ---- RP2040: sound shared between the cores ----
// Core 0 logs the sound chip writes of each line into a ring; core 1 synthesizes lines between
// video lines, core 0 while it waits on core 1 and at the end of the frame. A hardware
// spinlock keeps synthesis on one core at a time (in order, so the output is unchanged).
// RP2350: core 0 has plenty of time, sound is synthesized inline.
#if PICO_RP2040
#define SND_SHARED 1
#define SND_RING 1024       // words, power of 2
static uint32_t s_snd_ring[SND_RING];
static volatile uint32_t s_snd_write, s_snd_read;
static spin_lock_t *s_snd_lock;

static void in_ram(push_snd_line)(const uint32_t *ev, int n);
static int in_ram(snd_service)();
#else
#define SND_SHARED 0
static inline int snd_service() { return 0; }
#endif

// ---- core 0 -> core 1 line queue (VDP state per line) ----
#define QUEUE_LEN 8
static vdp_line_state_t s_queue[QUEUE_LEN];
static volatile uint32_t s_q_write, s_q_read;
static volatile bool s_core1_run;
static uint16_t __attribute__((aligned(4))) s_lines[2][VDP_MAX_W];

#if SND_SHARED
static void in_ram(push_snd_line)(const uint32_t *ev, int n) {
    const uint32_t need = (uint32_t) n + 1;
    while (SND_RING - (s_snd_write - s_snd_read) < need) {
        if (!snd_service()) tight_loop_contents();
    }
    uint32_t w = s_snd_write;
    s_snd_ring[w++ & (SND_RING - 1)] = (uint32_t) n;
    for (int i = 0; i < n; i++) s_snd_ring[w++ & (SND_RING - 1)] = ev[i];
    __dmb();
    s_snd_write = w;
    __sev();
}

// synthesizes one sound line if one is queued and no other core is on it; 1 if it did
static int in_ram(snd_service)() {
    static uint32_t ev[SND_EV_MAX];
    if (s_snd_read == s_snd_write) return 0;
    if (!*s_snd_lock) return 0;     // reading the spinlock = try-lock
    if (s_snd_read == s_snd_write) {
        __dmb();
        *s_snd_lock = 0;
        return 0;
    }
    __dmb();
    uint32_t r = s_snd_read;
    const uint32_t n = s_snd_ring[r++ & (SND_RING - 1)];
    for (uint32_t i = 0; i < n; i++) ev[i] = s_snd_ring[r++ & (SND_RING - 1)];
    __dmb();
    s_snd_read = r;
    snd_render_line(ev, (int) n);
    __dmb();
    *s_snd_lock = 0;
    __sev();
    return 1;
}

// end of frame: every queued sound line synthesized (by whichever core) before playing
static void in_ram(snd_drain)() {
    for (;;) {
        if (snd_service()) continue;
        if (s_snd_read == s_snd_write && *s_snd_lock) {     // nothing queued, nobody on it
            __dmb();
            *s_snd_lock = 0;
            return;
        }
        tight_loop_contents();
    }
}
#endif

// the core fills the next free slot of the queue, then hands it over
static vdp_line_state_t *in_ram(line_slot)() {
    while (s_q_write - s_q_read >= QUEUE_LEN) {
        if (!SND_SHARED || !snd_service()) tight_loop_contents();
    }
    return &s_queue[s_q_write % QUEUE_LEN];
}

static void in_ram(push_line)(const vdp_line_state_t *st) {
    (void) st;      // the slot
    __dmb();
    s_q_write = s_q_write + 1;
    __sev();
}

// vblank: VRAM is about to change, every queued line must be rendered
static void in_ram(wait_frame_rendered)() {
    while (s_q_write != s_q_read) {
        if (!SND_SHARED || !snd_service()) tight_loop_contents();
    }
}

static void in_ram(core1_main)() {
    Display *display = s_core->getDisplay();
    int buf = 0;
    while (s_core1_run) {
        if (s_q_read == s_q_write) {
            if (!SND_SHARED || !snd_service()) __wfe();
            continue;
        }
        __dmb();
        const vdp_line_state_t *st = &s_queue[s_q_read % QUEUE_LEN];
        int crop, w;
        line_window(st->width, &crop, &w);
        if (st->line == 0) {
            display->flush();   // previous frame's last line is on the wire
            display->setDisplayBounds((int16_t) ((s_disp_w - w) / 2),
                                      (int16_t) ((s_disp_h - st->height) / 2), w, st->height);
        }
        uint16_t *dst = s_lines[buf];
        buf ^= 1;
        vdp_set_output_window(crop, crop + w);
        vdp_render_state(st, dst);
        __dmb();
        s_q_read = s_q_read + 1;
        Osd::line(dst + crop, st->line, w);
        display->put(dst + crop, w);    // DMA; waits for the previous line
#if SND_SHARED
        snd_service();                  // one sound line while this one is on the wire
#endif
    }
    display->flush();
    s_core1_run = true;     // acknowledge the stop
    while (true) __wfe();
}

static void core1_stop() {
    if (!s_core1_run) return;
    s_core1_run = false;
    __sev();
    while (!s_core1_run) tight_loop_contents();
    multicore_reset_core1();
    s_core1_run = false;
}

// flash writes (saves, config, "flash:" files) stop XIP: core 1 is stopped around them and
// restarted where it was (the line queue and the sound ring are kept)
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

static const md_video_t s_video = {
    .line = nullptr,
    .line_state = push_line,
    .vblank = wait_frame_rendered,
    .line_slot = line_slot,
};
#else
static void on_line(int line, const uint16_t *pixels, int width) {
    int crop, w;
    line_window(width, &crop, &w);
    const int h = md_vdp.height;
    s_core->getDisplay()->setCursor((int16_t) ((s_disp_w - w) / 2), (int16_t) ((s_disp_h - h) / 2 + line));
    s_core->getDisplay()->put(pixels + crop, (uint32_t) w);
}

static const md_video_t s_video = {
    .line = on_line,
    .line_state = nullptr,
    .vblank = nullptr,
    .line_slot = nullptr,
};
#endif

static const md_audio_t s_audio_cb = {
    .rate = MD_AUDIO_RATE,
    .samples = on_samples,
#if defined(PICO_BUILD) && SND_SHARED
    .events = push_snd_line,
#else
    .events = nullptr,
#endif
};

MDPico::MDPico(const Display::Settings &displaySettings) : Core(displaySettings, Genesis) {
    s_core = this;
    s_disp_w = displaySettings.displaySize.x;
    s_disp_h = displaySettings.displaySize.y;
    getAudio()->setup(MD_AUDIO_RATE, MD_AUDIO_MAX_FRAMES);
    getAudio()->setGain(5.0f);     // about the same loudness as the other cores
}

// ---- save states: streamed block by block from/to the file (no ~140 KB buffer) ----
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
        printf("MDPico: could not open %s for writing\r\n", path.c_str());
        return;
    }
    StateFile s{&file, 0};
    const int ret = md_state_save(state_write, &s);
    printf("MDPico: %s %s (%lu bytes)\r\n", ret ? "could not save state" : "state saved to",
           path.c_str(), (unsigned long) s.offset);
}

static void load_state(const std::string &path) {
    const Io::File file(path);
    if (!file.isOpen()) return;     // no state yet
    StateFile s{&file, 0};
    const int ret = md_state_load(state_read, &s);
    printf("MDPico: %s %s\r\n", ret == 0 ? "state loaded from" : ret == -1
           ? "ignoring state (other rom/version):" : "corrupt state, reset:", path.c_str());
}

// ---- battery SRAM (.srm: raw bytes as the 68k sees them, like other emulators) ----
static void load_sram(const std::string &path) {
    if (!md_cart.sram) return;
    const Io::File file(path);
    if (!file.isOpen()) return;
    const int32_t n = file.read(0, md_cart.sram_size, reinterpret_cast<char *>(md_cart.sram));
    md_cart.sram_dirty = 0;
    printf("MDPico: sram loaded from %s (%li bytes)\r\n", path.c_str(), (long) n);
}

static void save_sram(const std::string &path) {
    if (!md_cart.sram || !md_cart.sram_dirty) return;
    if (!writeSaveFile(path, md_cart.sram, md_cart.sram_size)) {
        printf("MDPico: could not save sram to %s\r\n", path.c_str());
        return;
    }
    md_cart.sram_dirty = 0;
    printf("MDPico: sram saved to %s\r\n", path.c_str());
}

bool MDPico::loadRom(const Io::File &file) {
    printf("MDPico::loadRom: %s\r\n", file.getName().c_str());
    m_romName = file.getName();
    m_sramPath = getSavesPath(Genesis) + "/" + Utility::removeExt(Utility::baseName(m_romName)) + ".srm";
    m_savePath = Utility::replace(m_sramPath, ".srm", ".sav");

    const auto rom = reinterpret_cast<const uint8_t *>(file.getPtr());
    if (!rom || md_init(rom, file.getLength(), &s_video, &s_audio_cb) < 0) {
        printf("MDPico::loadRom: invalid rom\r\n");
        return false;
    }

    // battery saves, then resume where the game was left (both saved by close(); the state
    // holds the SRAM too, so they agree)
    load_sram(m_sramPath);
    if (resumeState()) load_state(m_savePath);
    setStateHandlers(save_state, load_state);     // in-game menu
    s_save_watch.sync(md_cart.sram, md_cart.sram ? md_cart.sram_size : 0);

    getDisplay()->clear();
#ifdef PICO_BUILD
#if SND_SHARED
    if (!s_snd_lock) s_snd_lock = spin_lock_init((uint) spin_lock_claim_unused(true));
#endif
    getDisplay()->flush();
    s_core1_run = true;
    multicore_reset_core1();
    multicore_launch_core1(core1_main);
    io_flash_set_core1_pause(core1_flash_pause, core1_flash_resume);
#endif
    return true;
}

bool in_ram(MDPico::loop)() {
    if (!Core::loop()) {
#ifdef PICO_BUILD
        core1_stop();   // before anything writes to flash (config, saves)
#endif
        return false;
    }

    // retropico A -> MD B (main action), B -> MD A, SELECT -> MD C
    const uint16_t buttons = getInput()->getButtons();
    uint32_t pad = 0;
    if (buttons & Input::Button::UP) pad |= MD_PAD_UP;
    if (buttons & Input::Button::DOWN) pad |= MD_PAD_DOWN;
    if (buttons & Input::Button::LEFT) pad |= MD_PAD_LEFT;
    if (buttons & Input::Button::RIGHT) pad |= MD_PAD_RIGHT;
    if (buttons & Input::Button::B1) pad |= MD_PAD_B;
    if (buttons & Input::Button::B2) pad |= MD_PAD_A;
    if (buttons & Input::Button::SELECT) pad |= MD_PAD_C;
    if (buttons & Input::Button::START) pad |= MD_PAD_START;
    md_set_pad(0, pad);

    s_audio_frames = 0;
#ifdef PICO_BUILD
    // auto frameskip: skip the next render once emulation has fallen more than half a frame
    // behind real time; faster frames pay the lag back first
    const int32_t frame_us = md.pal ? 20120 : 16688;   // 49.70 / 59.92 Hz
    // lag = whole loop period (emulation, audio output, input, ...) against real time: when the
    // core keeps up, play() blocking on the audio output paces the loop and the lag stays ~0.
    // Audio blocks per buffer, so periods come irregularly: allow a frame of credit so they average.
    static uint64_t t_prev;
    const uint64_t t0 = time_us_64();
    if (t_prev) lag_us += (int32_t) (t0 - t_prev) - frame_us;
    // the last frame was skipped (cheap) and still took a whole frame: the audio output paces the
    // loop, the emulation is not behind (lag left over from a pause, loading...): forget it, or it
    // would skip every other frame forever
    if (t_prev && md.skip_render && (int32_t) (t0 - t_prev) > frame_us * 15 / 16) lag_us = 0;
    t_prev = t0;
    if (lag_us < -frame_us) lag_us = -frame_us;
    if (lag_us > 100000) lag_us = 100000;
    md.skip_render = frameskip() && lag_us > frame_us / 2 && !md.skip_render;
    md_run_frame();
    if (!md.skip_render) frameDrawn();     // pictures drawn (fps: frames emulated)
#if SND_SHARED
    snd_drain();
#endif
#else
    md_run_frame();
    if (getOverlay()->isVisible()) getOverlay()->onDraw({});
    getDisplay()->flip();
    frameDrawn();
#endif

    // paces the emulation on the audio output (blocks while the output buffers are full)
    // battery save: written a few seconds after the game changed it (not only when quitting)
    if (s_save_watch.poll(md_cart.sram, md_cart.sram ? md_cart.sram_size : 0)) save_sram(m_sramPath);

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

void MDPico::close() {
    printf("MDPico::close()\r\n");
#ifdef PICO_BUILD
    core1_stop();   // between frames, every sound line synthesized: the state is complete
    io_flash_set_core1_pause(nullptr, nullptr);
#endif
    save_sram(m_sramPath);
    save_state(m_savePath);
}
