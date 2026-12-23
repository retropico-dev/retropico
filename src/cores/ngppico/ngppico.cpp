//
// ngppico (Neo Geo Pocket / Pocket Color) core for retropico (RP2040, RP2350 and Linux)
//
// Pico: core 0 runs the emulation (TLCS-900/H, K2GE, Z80 + PSG); each drawn row (160 RGB565 pixels) goes into a
// small ring, core 1 scales it by 1.5 (240 x 228, centred) and streams it straight to the LCD
// (direct draw, no frame buffer).
// Linux: rows are scaled inline and flipped at the end of the frame.
//

#include "platform.h"
#include "ngppico.h"
#include "retropico_osd.h"

extern "C" {
#include "ngp.h"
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

#define NGP_AUDIO_RATE 32000
#define NGP_AUDIO_MAX_FRAMES 1024  // per emulated frame (~534)
#define OUT_W (NGP_W * 3 / 2)      // 240 x 228: the picture scaled by 1.5
#define OUT_H (NGP_H * 3 / 2)

static NGPPico *s_core;
static int s_disp_w, s_disp_h;

// 1.5x: every pair of pixels becomes three (the middle one blends them when they differ)
static void in_ram(scale_row)(uint16_t *d, const uint16_t *s) {
    for (int x = 0; x < NGP_W; x += 2, s += 2, d += 3) {
        const uint16_t a = s[0], b = s[1];
        d[0] = a;
        d[1] = a == b ? a : (uint16_t) (((a & 0xf7de) >> 1) + ((b & 0xf7de) >> 1));
        d[2] = b;
    }
}

static int16_t s_audio[NGP_AUDIO_MAX_FRAMES * 2];
static int s_audio_frames;

static void in_ram(on_audio)(const int16_t *lr, int frames) {
    if (s_audio_frames + frames > NGP_AUDIO_MAX_FRAMES) frames = NGP_AUDIO_MAX_FRAMES - s_audio_frames;
    if (frames <= 0) return;
    memcpy(&s_audio[s_audio_frames * 2], lr, (size_t) frames * 4);
    s_audio_frames += frames;
}

#ifdef PICO_BUILD
// line ring: core 0 -> core 1
#define RING 8
static uint16_t __attribute__((aligned(4))) s_ring_px[RING][NGP_W];
static uint8_t s_ring_y[RING];
static volatile uint32_t s_head, s_tail;
static volatile bool s_core1_run;
static uint16_t __attribute__((aligned(4))) s_out[2][OUT_W];

// core 0: queue a drawn line (waits while the ring is full)
static void in_ram(on_line)(int y, const uint16_t *px) {
    while (s_head - s_tail >= RING) __wfe();
    const uint32_t i = s_head % RING;
    memcpy(s_ring_px[i], px, sizeof(s_ring_px[0]));
    s_ring_y[i] = (uint8_t) y;
    __dmb();
    s_head = s_head + 1;
    __sev();
}

// core 1: scale queued rows and send them, in order (even rows twice)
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
            display->flush();   // previous frame's last row is on the wire
            display->setDisplayBounds((int16_t) ((s_disp_w - OUT_W) / 2), (int16_t) ((s_disp_h - OUT_H) / 2),
                                      OUT_W, OUT_H);
        }
        uint16_t *dst = s_out[buf];
        buf ^= 1;
        // the other buffer may still be on the wire
        scale_row(dst, s_ring_px[i]);
        __dmb();
        s_tail = s_tail + 1;
        __sev();
        Osd::line(dst, y, OUT_W);
        display->put(dst, OUT_W);
        if (!(y & 1)) display->put(dst, OUT_W);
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
static uint16_t s_row[OUT_W];

static void on_line(int y, const uint16_t *px) {
    scale_row(s_row, px);
    const int16_t x0 = (int16_t) ((s_disp_w - OUT_W) / 2), y0 = (int16_t) ((s_disp_h - OUT_H) / 2 + (y * 3 + (y & 1)) / 2);
    for (int r = 0; r < (y & 1 ? 1 : 2); r++) {
        s_core->getDisplay()->setCursor(x0, (int16_t) (y0 + r));
        s_core->getDisplay()->put(s_row, OUT_W);
    }
}
#endif

NGPPico::NGPPico(const Display::Settings &displaySettings) : Core(displaySettings, Ngp) {
    s_core = this;
    s_disp_w = displaySettings.displaySize.x;
    s_disp_h = displaySettings.displaySize.y;
    getAudio()->setup(NGP_AUDIO_RATE, NGP_AUDIO_MAX_FRAMES);
    getAudio()->setGain(5.0f);     // about the same loudness as the other cores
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
        printf("NGPPico: could not open %s for writing\r\n", path.c_str());
        return;
    }
    StateFile s{&file, 0};
    const int ret = ngp_state_save(state_write, &s);
    printf("NGPPico: %s %s (%lu bytes)\r\n", ret ? "could not save state" : "state saved to",
           path.c_str(), (unsigned long) s.offset);
}

static void load_state(const std::string &path) {
    const Io::File file(path);
    if (!file.isOpen()) return;     // no state yet
    StateFile s{&file, 0};
    const int ret = ngp_state_load(state_read, &s);
    printf("NGPPico: %s %s\r\n", ret == 0 ? "state loaded from" : ret == -1
           ? "ignoring state (other rom/version):" : "corrupt state, reset:", path.c_str());
}

// game saves: the cartridge flash pages the game rewrote, each stored as its offset + 8 KB
static void load_sram(const std::string &path) {
    const Io::File file(path);
    if (!file.isOpen()) return;
    static uint8_t page[0x2000];
    uint32_t pos = 0, off, n = 0;
    while (file.read(pos, 4, reinterpret_cast<char *>(&off)) == 4 &&
           file.read(pos + 4, sizeof(page), reinterpret_cast<char *>(page)) == (int32_t) sizeof(page)) {
        if (!ngp_flash_restore(off, page)) n++;
        pos += 4 + sizeof(page);
    }
    printf("NGPPico: %lu flash pages loaded from %s\r\n", (unsigned long) n, path.c_str());
}

static void save_sram(const std::string &path) {
    if (!ngp.flash_dirty) return;
    const Io::File file(path, Io::File::OpenMode::Write);
    bool ok = file.isOpen();
    for (int i = 0; ok && i < ngp_flash_count(); i++) {
        uint32_t off;
        const uint8_t *pg = ngp_flash_page(i, &off);
        const uint32_t pos = (uint32_t) i * (4 + 0x2000);
        ok = file.write(pos, 4, reinterpret_cast<const char *>(&off)) == 4 &&
             file.write(pos + 4, 0x2000, reinterpret_cast<const char *>(pg)) == 0x2000;
    }
    printf("NGPPico: %s %s\r\n", ok ? "flash pages saved to" : "could not save flash pages to", path.c_str());
    if (ok) ngp.flash_dirty = 0;
}

// the BIOS (64 KB, not distributable) comes from the SD card; on the Pico it is copied once to the
// flash file system, so it is read in place like the rom
#define NGP_BIOS_SD "sd:/bios/ngp.bin"
static const uint8_t *load_bios() {
#ifdef PICO_BUILD
    const std::string fp = "flash:/bios/ngp.bin";
    {
        const Io::File f(fp);
        if (f.isOpen() && f.getLength() == 0x10000 && f.getPtr()) return f.getPtr();
    }
    Io::create("flash:/bios/");
    printf("NGPPico: copying %s to %s\r\n", NGP_BIOS_SD, fp.c_str());
    if (!Io::copy(NGP_BIOS_SD, fp)) return nullptr;
    const Io::File f(fp);
    return f.isOpen() && f.getLength() == 0x10000 ? f.getPtr() : nullptr;
#else
    static uint8_t bios[0x10000];
    const Io::File f(NGP_BIOS_SD);
    return f.isOpen() && f.read(0, sizeof(bios), reinterpret_cast<char *>(bios)) == (int32_t) sizeof(bios) ? bios : nullptr;
#endif
}

bool NGPPico::loadRom(const Io::File &file) {
    printf("NGPPico::loadRom: %s\r\n", file.getName().c_str());
    m_romName = file.getName();
    m_sramPath = getSavesPath(Ngp) + "/" + Utility::removeExt(Utility::baseName(m_romName)) + ".srm";
    m_savePath = Utility::replace(m_sramPath, ".srm", ".sav");

    ngp_video_line = on_line;
    ngp_audio_out = on_audio;
    ngp_audio_rate = NGP_AUDIO_RATE;
    ngp_wallclock = nullptr;   // the clock starts at 2000-01-01
    const uint8_t *bios = load_bios();
    if (!bios) {
        printf("NGPPico::loadRom: BIOS not found (%s, 64 KB)\r\n", NGP_BIOS_SD);
        return false;
    }
    const auto rom = reinterpret_cast<const uint8_t *>(file.getPtr());
    uint32_t size = file.getLength();
    if (size > 0x400000) size = 0x400000;
    if (!rom || ngp_load(bios, rom, size)) {
        printf("NGPPico::loadRom: invalid rom\r\n");
        return false;
    }
    printf("NGPPico: '%s' %s, %lu KB\r\n", ngp.title, ngp.color ? "color" : "mono", (unsigned long) (size >> 10));
    // game saves, then resume where the game was left (both saved by close())
    load_sram(m_sramPath);
    if (resumeState()) load_state(m_savePath);
    setStateHandlers(save_state, load_state);     // in-game menu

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

bool in_ram(NGPPico::loop)() {
    if (!Core::loop()) {
#ifdef PICO_BUILD
        core1_stop();   // before anything writes to flash (config, saves)
#endif
        return false;
    }

    // retropico A -> A, B -> B, START -> Option (SELECT + START quits)
    const uint16_t buttons = getInput()->getButtons();
    uint8_t pad = 0;
    if (buttons & Input::Button::UP) pad |= NGP_UP;
    if (buttons & Input::Button::DOWN) pad |= NGP_DOWN;
    if (buttons & Input::Button::LEFT) pad |= NGP_LEFT;
    if (buttons & Input::Button::RIGHT) pad |= NGP_RIGHT;
    if (buttons & Input::Button::B1) pad |= NGP_A;
    if (buttons & Input::Button::B2) pad |= NGP_B;
    if (buttons & Input::Button::START) pad |= NGP_OPTION;
    ngp_set_pad(pad);

    s_audio_frames = 0;
#ifdef PICO_BUILD
    // auto frameskip: skip the next render once emulation has fallen more than half a frame
    // behind real time; faster frames pay the lag back first
    const int32_t frame_us = 16680;     // 59.95 Hz
    // lag = whole loop period (emulation, audio output, input, ...) against real time: when the
    // core keeps up, play() blocking on the audio output paces the loop and the lag stays ~0.
    // Audio blocks per buffer, so periods come irregularly: allow a frame of credit so they average.
    static uint64_t t_prev;
    const uint64_t t0 = time_us_64();
    if (t_prev) lag_us += (int32_t) (t0 - t_prev) - frame_us;
    // the last frame was skipped (cheap) and still took a whole frame: the audio output paces the
    // loop, the emulation is not behind (lag left over from a pause, loading...): forget it, or it
    // would skip every other frame forever
    if (t_prev && ngp.skip_render && (int32_t) (t0 - t_prev) > frame_us * 15 / 16) lag_us = 0;
    t_prev = t0;
    if (lag_us < -frame_us) lag_us = -frame_us;
    if (lag_us > 100000) lag_us = 100000;
    ngp.skip_render = frameskip() && lag_us > frame_us / 2 && !ngp.skip_render;
    ngp_run_frame();
    if (!ngp.skip_render) frameDrawn();     // pictures drawn (fps: frames emulated)
#else
    ngp_run_frame();
    if (getOverlay()->isVisible()) getOverlay()->onDraw({});
    getDisplay()->flip();
    frameDrawn();
#endif

    // paces the emulation on the audio output (blocks while the output buffers are full)
    // game saves (the cartridge flash): written a few seconds after the game rewrote it, not only
    // when quitting. Checked every two seconds; written at the second check that finds it changed.
    static int save_frames, save_checks;
    if (++save_frames >= 120) {
        save_frames = 0;
        if (!ngp.flash_dirty) save_checks = 0;
        else if (++save_checks >= 2) {
            save_checks = 0;
            save_sram(m_sramPath);
        }
    }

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

void NGPPico::close() {
    printf("NGPPico::close()\r\n");
#ifdef PICO_BUILD
    core1_stop();   // every queued line sent
    io_flash_set_core1_pause(nullptr, nullptr);
#endif
    save_sram(m_sramPath);
    save_state(m_savePath);
}
