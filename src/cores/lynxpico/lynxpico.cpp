//
// lynxpico (Atari Lynx) core for retropico (RP2040, RP2350 and Linux)
//
// Pico: core 0 runs the emulation (65SC02, Mikey, Suzy); each displayed row (4-bit pixels and the palette)
// goes into a small ring, core 1 turns it into colours, scales it (see set_screen, centred) and streams
// it straight to the LCD (direct draw, no frame buffer).
// Linux: rows are scaled inline and flipped at the end of the frame.
//

#include "platform.h"
#include "lynxpico.h"
#include "retropico_osd.h"

extern "C" {
#include "lynx.h"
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

#define LYNX_AUDIO_RATE 32000
#define LYNX_AUDIO_MAX_FRAMES 2048  // per emulated frame (~534, up to 1280 for a 40 ms frame)
#define OUT_MAX_W (LYNX_W * 2)

static LynxPico *s_core;
static int s_disp_w, s_disp_h;

// Picture on the screen: 320x204 (2x) when it fits, else 240 wide (1.5x): 153 lines (every other line
// twice: the right proportions) or, "tall", 204 (every line twice, less of the screen left black)
struct Screen {
    int16_t x, y;
    uint16_t w, h;
    bool twice;     // every line is sent twice, not only the even ones
};
static Screen s_screen;

static bool screen_2x() { return s_disp_w >= LYNX_W * 2 && s_disp_h >= LYNX_H * 2; }

// only while core 1 is stopped
static void set_screen(bool tall) {
    s_screen.twice = tall || screen_2x();
    s_screen.w = screen_2x() ? LYNX_W * 2 : LYNX_W * 3 / 2;
    s_screen.h = s_screen.twice ? LYNX_H * 2 : LYNX_H * 3 / 2;
    s_screen.x = (int16_t) ((s_disp_w - s_screen.w) / 2);
    s_screen.y = (int16_t) ((s_disp_h - s_screen.h) / 2);
}

// 2x: every pixel twice. 1.5x: every pair of pixels becomes three (the middle one blends them when they differ)
static void in_ram(scale_row)(uint16_t *d, const uint16_t *s) {
    if (s_screen.w == LYNX_W * 2) {
        for (int x = 0; x < LYNX_W; x++, d += 2) d[0] = d[1] = s[x];
        return;
    }
    for (int x = 0; x < LYNX_W; x += 2, s += 2, d += 3) {
        const uint16_t a = s[0], b = s[1];
        d[0] = a;
        d[1] = a == b ? a : (uint16_t) (((a & 0xf7de) >> 1) + ((b & 0xf7de) >> 1));
        d[2] = b;
    }
}

static int16_t s_audio[LYNX_AUDIO_MAX_FRAMES * 2];
static int s_audio_frames;

static void in_ram(on_audio)(const int16_t *lr, int frames) {
    if (s_audio_frames + frames > LYNX_AUDIO_MAX_FRAMES) frames = LYNX_AUDIO_MAX_FRAMES - s_audio_frames;
    if (frames <= 0) return;
    memcpy(&s_audio[s_audio_frames * 2], lr, (size_t) frames * 4);
    s_audio_frames += frames;
}

#ifdef PICO_BUILD
// line ring: core 0 -> core 1
#define RING 32
static lynx_line_t s_ring[RING];
static volatile uint32_t s_head, s_tail;
static volatile bool s_core1_run;
static uint16_t __attribute__((aligned(4))) s_out[2][OUT_MAX_W];

// core 0: room for a displayed line (waits while the ring is full), then queue it
static lynx_line_t *in_ram(line_get)(int) {
    while (s_head - s_tail >= RING) __wfe();
    return &s_ring[s_head % RING];
}

static void in_ram(line_put)(lynx_line_t *) {
    __dmb();
    s_head = s_head + 1;
    __sev();
}

// core 1: scale queued rows and send them, in order
static void in_ram(core1_main)() {
    Display *display = s_core->getDisplay();
    static uint16_t px[LYNX_W];
    const int w = s_screen.w;
    int buf = 0;
    while (s_core1_run || s_tail != s_head) {
        if (s_tail == s_head) {
            __wfe();
            continue;
        }
        __dmb();
        const lynx_line_t *line = &s_ring[s_tail % RING];
        const int y = line->y;
        if (y == 0) {
            display->flush();   // previous frame's last row is on the wire
            display->setDisplayBounds(s_screen.x, s_screen.y, s_screen.w, s_screen.h);
        }
        uint16_t *dst = s_out[buf];
        buf ^= 1;
        // the other buffer may still be on the wire
        lynx_line_draw(line, px);
        __dmb();
        s_tail = s_tail + 1;
        __sev();
        scale_row(dst, px);
        Osd::line(dst, y, w);
        display->put(dst, w);
        if (s_screen.twice || !(y & 1)) display->put(dst, w);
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
static uint16_t s_row[OUT_MAX_W];

static void on_line(int y, const uint16_t *px) {
    scale_row(s_row, px);
    const int y0 = s_screen.y + (s_screen.twice ? y * 2 : (y * 3 + (y & 1)) / 2);
    for (int r = 0; r < (s_screen.twice || !(y & 1) ? 2 : 1); r++) {
        s_core->getDisplay()->setCursor(s_screen.x, (int16_t) (y0 + r));
        s_core->getDisplay()->put(s_row, s_screen.w);
    }
}
#endif

LynxPico::LynxPico(const Display::Settings &displaySettings) : Core(displaySettings, Lynx) {
    s_core = this;
    s_disp_w = displaySettings.displaySize.x;
    s_disp_h = displaySettings.displaySize.y;
    set_screen(p_config->getLynxTall());
    getAudio()->setup(LYNX_AUDIO_RATE, LYNX_AUDIO_MAX_FRAMES);
}

// in-game menu (core 1 is stopped): only the 240 px wide screens have a choice
const char *LynxPico::screenMode() const {
    if (screen_2x()) return nullptr;
    return p_config->getLynxTall() ? "TALL" : "NORMAL";
}

void LynxPico::nextScreenMode() {
    p_config->setLynxTall(!p_config->getLynxTall());
    set_screen(p_config->getLynxTall());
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
        printf("LynxPico: could not open %s for writing\r\n", path.c_str());
        return;
    }
    StateFile s{&file, 0};
    const int ret = lynx_state_save(state_write, &s);
    printf("LynxPico: %s %s (%lu bytes)\r\n", ret ? "could not save state" : "state saved to",
           path.c_str(), (unsigned long) s.offset);
}

static void load_state(const std::string &path) {
    const Io::File file(path);
    if (!file.isOpen()) return;     // no state yet
    StateFile s{&file, 0};
    const int ret = lynx_state_load(state_read, &s);
    printf("LynxPico: %s %s\r\n", ret == 0 ? "state loaded from" : ret == -1
           ? "ignoring state (other rom/version):" : "corrupt state, reset:", path.c_str());
}

// the boot ROM (512 bytes, not distributable) comes from the SD card
#define LYNX_BIOS_SD "sd:/bios/lynxboot.img"
static const uint8_t *load_bios() {
    static uint8_t bios[512];
    const Io::File f(LYNX_BIOS_SD);
    return f.isOpen() && f.read(0, sizeof(bios), reinterpret_cast<char *>(bios)) == (int32_t) sizeof(bios) ? bios : nullptr;
}

bool LynxPico::loadRom(const Io::File &file) {
    printf("LynxPico::loadRom: %s\r\n", file.getName().c_str());
    m_romName = file.getName();
    m_sramPath = getSavesPath(Lynx) + "/" + Utility::removeExt(Utility::baseName(m_romName)) + ".srm";
    m_savePath = Utility::replace(m_sramPath, ".srm", ".sav");

#ifdef PICO_BUILD
    lynx_line_get = line_get;
    lynx_line_put = line_put;
#else
    lynx_video_line = on_line;
#endif
    lynx_audio_out = on_audio;
    lynx_audio_rate = LYNX_AUDIO_RATE;
    const uint8_t *bios = load_bios();
    if (!bios) {
        printf("LynxPico::loadRom: boot ROM not found (%s, 512 bytes)\r\n", LYNX_BIOS_SD);
        return false;
    }
    const auto rom = reinterpret_cast<const uint8_t *>(file.getPtr());
    uint32_t size = file.getLength();
    if (size > 0x80040) size = 0x80040;   // 512 KB + .lnx header
    if (!rom || lynx_load(bios, rom, size)) {
        printf("LynxPico::loadRom: invalid rom\r\n");
        return false;
    }
    printf("LynxPico: '%s', %lu KB\r\n", lynx.title, (unsigned long) (size >> 10));
    // resume where the game was left (saved by close())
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

bool in_ram(LynxPico::loop)() {
    if (!Core::loop()) {
#ifdef PICO_BUILD
        core1_stop();   // before anything writes to flash (config, saves)
#endif
        return false;
    }

    // retropico A -> A, B -> B, SELECT -> Option 1, START -> Pause (SELECT + START quits)
    const uint16_t buttons = getInput()->getButtons();
    uint16_t pad = 0;
    if (buttons & Input::Button::UP) pad |= LYNX_UP;
    if (buttons & Input::Button::DOWN) pad |= LYNX_DOWN;
    if (buttons & Input::Button::LEFT) pad |= LYNX_LEFT;
    if (buttons & Input::Button::RIGHT) pad |= LYNX_RIGHT;
    if (buttons & Input::Button::B1) pad |= LYNX_A;
    if (buttons & Input::Button::B2) pad |= LYNX_B;
    if (buttons & Input::Button::SELECT) pad |= LYNX_OPT1;
    if (buttons & Input::Button::START) pad |= LYNX_PAUSE;
    lynx_set_pad(pad);

    s_audio_frames = 0;
#ifdef PICO_BUILD
    // auto frameskip: skip the next render once emulation has fallen more than half a frame
    // behind real time; faster frames pay the lag back first
    const int32_t frame_us = (int32_t) lynx_frame_us();   // from the game's timer setup (~60 Hz)
    // lag = whole loop period (emulation, audio output, input, ...) against real time: when the
    // core keeps up, play() blocking on the audio output paces the loop and the lag stays ~0.
    // Audio blocks per buffer, so periods come irregularly: allow a frame of credit so they average.
    static uint64_t t_prev;
    const uint64_t t0 = time_us_64();
    if (t_prev) lag_us += (int32_t) (t0 - t_prev) - frame_us;
    // the last frame was skipped (cheap) and still took a whole frame: the audio output paces the
    // loop, the emulation is not behind (lag left over from a pause, loading...): forget it, or it
    // would skip every other frame forever
    if (t_prev && lynx.skip_render && (int32_t) (t0 - t_prev) > frame_us * 15 / 16) lag_us = 0;
    t_prev = t0;
    if (lag_us < -frame_us) lag_us = -frame_us;
    if (lag_us > 100000) lag_us = 100000;
    lynx.skip_render = frameskip() && lag_us > frame_us / 2 && !lynx.skip_render;
    lynx_run_frame();
    if (!lynx.skip_render) frameDrawn();     // pictures drawn (fps: frames emulated)
#else
    lynx_run_frame();
    if (getOverlay()->isVisible()) getOverlay()->onDraw({});
    getDisplay()->flip();
    frameDrawn();
#endif

    // paces the emulation on the audio output (blocks while the output buffers are full)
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

void LynxPico::close() {
    printf("LynxPico::close()\r\n");
#ifdef PICO_BUILD
    core1_stop();   // every queued line sent
    io_flash_set_core1_pause(nullptr, nullptr);
#endif
    save_state(m_savePath);
}
