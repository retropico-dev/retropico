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

extern "C" {
#include "snes.h"
#include "ppu.h"
}

#ifdef PICO_BUILD
#include "pico/multicore.h"
#include "hardware/sync.h"
#endif

using namespace retropico;
using namespace p2d;

#define SNES_AUDIO_RATE 32000       // the DSP's native rate
#define SNES_AUDIO_MAX_FRAMES 1024  // per emulated frame (~534)

static SNESPico *s_core;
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
static uint16_t s_q_line[PPU_RING];
static volatile uint32_t s_q_write, s_q_read;       // s_q_write: core 0 only, s_q_read: core 1 only
static volatile bool s_core1_run;
static uint16_t __attribute__((aligned(4))) s_lines[2][SN_W];
static int s_buf;

static void in_ram(post_line)(int line) {
    while (s_q_write - s_q_read >= PPU_RING - 1) tight_loop_contents();
    s_q_line[s_q_write % PPU_RING] = (uint16_t) line;
    __dmb();
    s_q_write = s_q_write + 1;
    __sev();
}

static void in_ram(mem_sync)() {
    while (s_q_write != s_q_read) tight_loop_contents();
}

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
    display->put(dst, (uint32_t) s_line_w);
}

static void in_ram(core1_main)() {
    while (s_core1_run) {
        if (s_q_read == s_q_write) {
            __wfe();
            continue;
        }
        __dmb();
        ppu_render_posted(s_q_line[s_q_read % PPU_RING]);
        __dmb();
        s_q_read = s_q_read + 1;
    }
    s_core->getDisplay()->flush();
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
    getAudio()->setup(SNES_AUDIO_RATE, SNES_AUDIO_MAX_FRAMES);
}

// ---- battery SRAM (.srm: raw bytes, like other emulators) ----
static void load_sram(const std::string &path) {
    if (!sn.sram_size) return;
    const Io::File file(path);
    if (!file.isOpen()) return;
    const int32_t n = file.read(0, sn.sram_size, reinterpret_cast<char *>(sn.sram));
    printf("SNESPico: sram loaded from %s (%li bytes)\r\n", path.c_str(), (long) n);
}

static void save_sram(const std::string &path) {
    if (!sn.sram_size) return;
    const Io::File file(path, Io::File::OpenMode::Write);
    if (!file.isOpen() ||
        file.write(0, sn.sram_size, reinterpret_cast<const char *>(sn.sram)) != (int32_t) sn.sram_size) {
        printf("SNESPico: could not save sram to %s\r\n", path.c_str());
        return;
    }
    printf("SNESPico: sram saved to %s\r\n", path.c_str());
}

bool SNESPico::loadRom(const Io::File &file) {
    printf("SNESPico::loadRom: %s\r\n", file.getName().c_str());
    m_romName = file.getName();
    m_sramPath = getSavesPath(Snes) + "/" + Utility::removeExt(Utility::baseName(m_romName)) + ".srm";

    sn_video_line = on_line;
    sn_audio_out = on_audio;
#ifdef PICO_BUILD
    ppu_line_post = post_line;
    ppu_mem_sync = mem_sync;
#endif
    const auto rom = reinterpret_cast<const uint8_t *>(file.getPtr());
    if (!rom || sn_load(rom, file.getLength()) < 0) {
        printf("SNESPico::loadRom: invalid rom\r\n");
        return false;
    }
    printf("SNESPico: '%s' %s, %lu KB, sram %lu bytes, %s\r\n", sn.title, sn.hirom ? "HiROM" : "LoROM",
           (unsigned long) (sn.rom_size >> 10), (unsigned long) sn.sram_size, sn.pal ? "PAL" : "NTSC");
    load_sram(m_sramPath);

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
    // auto frameskip: skip the next render when emulation alone was too slow
    static bool late;
    sn.skip_render = late && !sn.skip_render;
    const uint64_t t0 = time_us_64();
    sn_run_frame();
    late = time_us_64() - t0 > 15000;
#else
    sn_run_frame();
    if (getOverlay()->isVisible()) getOverlay()->onDraw({});
    getDisplay()->flip();
#endif

    // paces the emulation on the audio output (blocks while the output buffers are full)
    if (s_audio_frames) getAudio()->play(s_audio, s_audio_frames);

    return true;
}

void SNESPico::close() {
    printf("SNESPico::close()\r\n");
#ifdef PICO_BUILD
    core1_stop();
    io_flash_set_core1_pause(nullptr, nullptr);
#endif
    save_sram(m_sramPath);
}
