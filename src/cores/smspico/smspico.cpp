//
// smspico (Master System / Game Gear) core for retropico (RP2040, RP2350 and Linux)
//
// Pico: core 0 runs the emulation (Z80, VDP, PSG); each drawn row (RGB565) goes into a small ring,
// core 1 streams it straight to the LCD (direct draw, no frame buffer): Master System rows centred
// (on a 240-wide LCD, their middle 240 pixels), Game Gear rows scaled by 1.5 (240 x 216, centred).
// Linux: the same, drawn inline and flipped at the end of the frame.
//

#include "platform.h"
#include "smspico.h"
#include "retropico_osd.h"
#include "retropico_save.h"
#include "retropico_region.h"

extern "C" {
#include "sms.h"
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

#define SMS_AUDIO_RATE 32000
#define SMS_AUDIO_MAX_FRAMES 1100 // per emulated frame (~534, PAL ~644)
#define GG_OUT_W (GG_W * 3 / 2)   // 240 x 216: the Game Gear picture scaled by 1.5
#define GG_OUT_H (GG_H * 3 / 2)

static SMSPico *s_core;
static SaveWatch s_save_watch;
static int s_disp_w, s_disp_h;

// picture placement for the current frame: output width, height, source x offset
static void in_ram(frame_geometry)(int *w, int *h, int *sx) {
    if (sms.gg) { *w = GG_OUT_W; *h = GG_OUT_H; *sx = 0; return; }
    *w = s_disp_w < SMS_W ? s_disp_w : SMS_W;
    *h = sms.height;
    *sx = (SMS_W - *w) / 2;
}

// 1.5x: every pair of pixels becomes three (the middle one blends them when they differ)
static void in_ram(scale_row)(uint16_t *d, const uint16_t *s) {
    for (int x = 0; x < GG_W; x += 2, s += 2, d += 3) {
        const uint16_t a = s[0], b = s[1];
        d[0] = a;
        d[1] = a == b ? a : (uint16_t) (((a & 0xf7de) >> 1) + ((b & 0xf7de) >> 1));
        d[2] = b;
    }
}

static int16_t s_audio[SMS_AUDIO_MAX_FRAMES * 2];
static int s_audio_frames;

static void in_ram(on_audio)(const int16_t *lr, int frames) {
    if (s_audio_frames + frames > SMS_AUDIO_MAX_FRAMES) frames = SMS_AUDIO_MAX_FRAMES - s_audio_frames;
    if (frames <= 0) return;
    memcpy(&s_audio[s_audio_frames * 2], lr, (size_t) frames * 4);
    s_audio_frames += frames;
}

#ifdef PICO_BUILD
// line ring: core 0 -> core 1
#define RING 8
static uint16_t __attribute__((aligned(4))) s_ring_px[RING][SMS_W];
static uint8_t s_ring_y[RING];
static volatile uint32_t s_head, s_tail;
static volatile bool s_core1_run;
static uint16_t __attribute__((aligned(4))) s_out[2][SMS_W];

// core 0: queue a drawn line (waits while the ring is full)
static void in_ram(on_line)(int y, const uint16_t *px) {
    while (s_head - s_tail >= RING) __wfe();
    const uint32_t i = s_head % RING;
    memcpy(s_ring_px[i], px, (size_t) sms.width * 2);
    s_ring_y[i] = (uint8_t) y;
    __dmb();
    s_head = s_head + 1;
    __sev();
}

// core 1: send queued rows in order (Game Gear: scaled, even rows twice)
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
        int w, h, sx;
        frame_geometry(&w, &h, &sx);
        if (y == 0) {
            display->flush();   // previous frame's last row is on the wire
            display->setDisplayBounds((int16_t) ((s_disp_w - w) / 2), (int16_t) ((s_disp_h - h) / 2),
                                      (int16_t) w, (int16_t) h);
        }
        uint16_t *dst = s_out[buf];
        buf ^= 1;
        // the other buffer may still be on the wire
        if (sms.gg) scale_row(dst, s_ring_px[i]);
        else memcpy(dst, s_ring_px[i] + sx, (size_t) w * 2);
        __dmb();
        s_tail = s_tail + 1;
        __sev();
        Osd::line(dst, y, w);
        display->put(dst, w);
        if (sms.gg && !(y & 1)) display->put(dst, w);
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
static uint16_t s_row[SMS_W];

static void on_line(int y, const uint16_t *px) {
    int w, h, sx;
    frame_geometry(&w, &h, &sx);
    const int16_t x0 = (int16_t) ((s_disp_w - w) / 2);
    if (!sms.gg) {
        s_core->getDisplay()->setCursor(x0, (int16_t) ((s_disp_h - h) / 2 + y));
        s_core->getDisplay()->put(px + sx, w);
        return;
    }
    scale_row(s_row, px);
    const int16_t y0 = (int16_t) ((s_disp_h - h) / 2 + (y * 3 + (y & 1)) / 2);
    for (int r = 0; r < (y & 1 ? 1 : 2); r++) {
        s_core->getDisplay()->setCursor(x0, (int16_t) (y0 + r));
        s_core->getDisplay()->put(s_row, w);
    }
}
#endif

SMSPico::SMSPico(const Display::Settings &displaySettings) : Core(displaySettings, Sms) {
    s_core = this;
    s_disp_w = displaySettings.displaySize.x;
    s_disp_h = displaySettings.displaySize.y;
    getAudio()->setup(SMS_AUDIO_RATE, SMS_AUDIO_MAX_FRAMES);
    getAudio()->setGain(4.5f);     // about the same loudness as the other cores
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
        printf("SMSPico: could not open %s for writing\r\n", path.c_str());
        return;
    }
    StateFile s{&file, 0};
    const int ret = sms_state_save(state_write, &s);
    printf("SMSPico: %s %s (%lu bytes)\r\n", ret ? "could not save state" : "state saved to",
           path.c_str(), (unsigned long) s.offset);
}

static void load_state(const std::string &path) {
    const Io::File file(path);
    if (!file.isOpen()) return;     // no state yet
    StateFile s{&file, 0};
    const int ret = sms_state_load(state_read, &s);
    printf("SMSPico: %s %s\r\n", ret == 0 ? "state loaded from" : ret == -1
           ? "ignoring state (other rom/version):" : "corrupt state, reset:", path.c_str());
}

static void load_sram(const std::string &path) {
    const Io::File file(path);
    if (!file.isOpen()) return;
    const int32_t n = file.read(0, sms.sram_size, reinterpret_cast<char *>(sms.sram));
    sms.sram_used = n > 0;
    printf("SMSPico: sram loaded from %s (%li bytes)\r\n", path.c_str(), (long) n);
}

static void save_sram(const std::string &path) {
    if (!sms.sram_used) return;     // the game never enabled its cartridge RAM
    if (!writeSaveFile(path, sms.sram, sms.sram_size)) {
        printf("SMSPico: could not save sram to %s\r\n", path.c_str());
        return;
    }
    printf("SMSPico: sram saved to %s\r\n", path.c_str());
}

bool SMSPico::loadRom(const Io::File &file) {
    printf("SMSPico::loadRom: %s\r\n", file.getName().c_str());
    m_romName = file.getName();
    const bool gg = Utility::endsWith(m_romName, ".gg") || Utility::endsWith(m_romName, ".GG");
    m_sramPath = getSavesPath(gg ? Gg : Sms) + "/" + Utility::removeExt(Utility::baseName(m_romName)) + ".srm";
    m_savePath = Utility::replace(m_sramPath, ".srm", ".sav");

    sms_video_line = on_line;
    sms_audio_out = on_audio;
    sms_audio_rate = SMS_AUDIO_RATE;
    // 50 Hz Master System for European releases
    sms_pal = isPalName(m_romName);
    const auto rom = reinterpret_cast<const uint8_t *>(file.getPtr());
    const int r = rom ? sms_load(rom, file.getLength(), gg ? 1 : -1) : -1;
    if (r) {
        printf("SMSPico::loadRom: invalid rom\r\n");
        return false;
    }
    printf("SMSPico: %s, mapper %d, %s\r\n", sms.gg ? "Game Gear" : "Master System", sms.mapper,
           sms_pal ? "PAL" : "NTSC");
    // battery saves, then resume where the game was left (both saved by close())
    load_sram(m_sramPath);
    if (resumeState()) load_state(m_savePath);
    setStateHandlers(save_state, load_state);     // in-game menu
    s_save_watch.sync(sms.sram, sms.sram_size);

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

bool in_ram(SMSPico::loop)() {
    if (!Core::loop()) {
#ifdef PICO_BUILD
        core1_stop();   // before anything writes to flash (config, saves)
#endif
        return false;
    }

    // retropico B1 -> button 1, B2 -> button 2, START / SELECT -> Game Gear START or Master System
    // PAUSE (SELECT + START quits)
    const uint16_t buttons = getInput()->getButtons();
    uint8_t pad = 0;
    if (buttons & Input::Button::UP) pad |= SMS_UP;
    if (buttons & Input::Button::DOWN) pad |= SMS_DOWN;
    if (buttons & Input::Button::LEFT) pad |= SMS_LEFT;
    if (buttons & Input::Button::RIGHT) pad |= SMS_RIGHT;
    if (buttons & Input::Button::B1) pad |= SMS_B1;
    if (buttons & Input::Button::B2) pad |= SMS_B2;
    if (buttons & (Input::Button::START | Input::Button::SELECT)) pad |= SMS_START;
    sms_set_pad(pad);

    s_audio_frames = 0;
#ifdef PICO_BUILD
    // auto frameskip: skip the next render once emulation has fallen more than half a frame
    // behind real time; faster frames pay the lag back first
    const int32_t frame_us = sms_pal ? 20120 : 16688;     // 49.70 / 59.92 Hz
    // lag = whole loop period (emulation, audio output, input, ...) against real time: when the
    // core keeps up, play() blocking on the audio output paces the loop and the lag stays ~0.
    // Audio blocks per buffer, so periods come irregularly: allow a frame of credit so they average.
    static uint64_t t_prev;
    const uint64_t t0 = time_us_64();
    if (t_prev) lag_us += (int32_t) (t0 - t_prev) - frame_us;
    // the last frame was skipped (cheap) and still took a whole frame: the audio output paces the
    // loop, the emulation is not behind (lag left over from a pause, loading...): forget it, or it
    // would skip every other frame forever
    if (t_prev && sms.skip_render && (int32_t) (t0 - t_prev) > frame_us * 15 / 16) lag_us = 0;
    t_prev = t0;
    if (lag_us < -frame_us) lag_us = -frame_us;
    if (lag_us > 100000) lag_us = 100000;
    sms.skip_render = frameskip() && lag_us > frame_us / 2 && !sms.skip_render;
    sms_run_frame();
    if (!sms.skip_render) frameDrawn();     // pictures drawn (fps: frames emulated)
#else
    sms_run_frame();
    if (getOverlay()->isVisible()) getOverlay()->onDraw({});
    getDisplay()->flip();
    frameDrawn();
#endif

    // paces the emulation on the audio output (blocks while the output buffers are full)
    // battery save: written a few seconds after the game changed it (not only when quitting)
    if (s_save_watch.poll(sms.sram, sms.sram_size)) save_sram(m_sramPath);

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

void SMSPico::close() {
    printf("SMSPico::close()\r\n");
#ifdef PICO_BUILD
    core1_stop();   // every queued line sent
    io_flash_set_core1_pause(nullptr, nullptr);
#endif
    save_sram(m_sramPath);
    save_state(m_savePath);
}
