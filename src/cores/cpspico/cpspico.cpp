//
// cpspico (Capcom CPS1 / CPS1.5) core for retropico (RP2350 and Linux only)
//
// A standalone arcade core: built as sd:/cores/cps.bin, written to the arcade bank by the UI when a
// .cps game is launched.
//
// Games are .cps packs (external/cores/cpspico/tools/cps1pack.py: a MAME zip, gfx pre-decoded),
// read in place from the flash file system like any other rom.
//
// Pico (same split as cpspico's own front-end):
//   core 0: 68000 + Z80 (cps_run_frame). Each visible line is a small snapshot of the video
//           registers, queued for core 1; the sound chip writes of each line are queued too.
//   core 1: synthesizes the queued sound first (it must not run dry), then renders the queued
//           lines (384 pixels), scales them to the display (320x224, or 240x168 on a 240 pixel
//           wide one) and streams them to the LCD (direct draw, no frame buffer).
//   The synthesized samples go back to core 0 through a ring, for the audio output.
// The same file built with MB_CPS2PICO is the CPS2 core (src/cores/cps2pico, sd:/cores/cp2.bin, .cp2 packs): the
// emulator library has the same interface, plus a store for the packs' second part (on the SD card, see cps2.h).
//
// Linux: lines are drawn inline and flipped at the end of the frame; sound is synthesized inline.
//

#include "platform.h"
#include "cpspico.h"
#include "retropico_osd.h"
#include "retropico_save.h"

extern "C" {
#include "cps1.h"
#ifdef MB_CPS2PICO
#include "cps2.h"
#endif
}

#ifdef PICO_BUILD
#include "pico/multicore.h"
#include "hardware/sync.h"
#include "st7789.h"
#ifdef MB_CPS2PICO
#include "hardware/dma.h"
#include "hardware/structs/xip_ctrl.h"
extern "C" {
#include "psram.h"
#include "ff.h"
}
#endif
#endif

using namespace retropico;
using namespace p2d;

#define CPS_AUDIO_RATE 32000
#define CPS_AUDIO_MAX_FRAMES 2048       // per emulated frame (~537)

static CPSPico *s_core;
static SaveWatch s_save_watch;
static int s_disp_w, s_disp_h, s_out_w, s_out_h;

#ifndef PICO_BUILD
static int16_t s_audio[CPS_AUDIO_MAX_FRAMES * 2];
static int s_audio_frames;
#endif

#define AVG(a, b) ((uint16_t) ((((a) & 0xf7de) >> 1) + (((b) & 0xf7de) >> 1)))

// 384 pens -> s_out_w RGB565 pixels: 6 -> 5 (320) or 8 -> 5 (240)
static void in_ram(scale_line)(const uint16_t *s, const uint16_t *pal, uint16_t *d) {
    if (s_out_w == 320) {
        for (int x = 0; x < CPS_W; x += 6, s += 6, d += 5) {
            d[0] = pal[s[0]];
            d[1] = pal[s[1]];
            d[2] = AVG(pal[s[2]], pal[s[3]]);
            d[3] = pal[s[4]];
            d[4] = pal[s[5]];
        }
    } else {
        for (int x = 0; x < CPS_W; x += 8, s += 8, d += 5) {
            d[0] = pal[s[0]];
            d[1] = AVG(pal[s[1]], pal[s[2]]);
            d[2] = pal[s[3]];
            d[3] = AVG(pal[s[4]], pal[s[5]]);
            d[4] = AVG(pal[s[6]], pal[s[7]]);
        }
    }
}

#ifdef PICO_BUILD
// ---- video: line snapshots (core 0 -> core 1) ----
#define RING 32
static cps_line_t s_ring[RING];
static volatile uint32_t s_ring_head, s_ring_tail;     // written by core 0 / core 1
static volatile uint32_t s_lines_done;                  // lines fully rendered (core 1)
static uint16_t __attribute__((aligned(4))) s_lcd_line[2][320];

static int snd_step();

static void in_ram(on_line)(const cps_line_t *l) {
    while (s_ring_head - s_ring_tail >= RING) if (!snd_step()) __wfe();     // core 1 behind: help with the sound
    if (s_out_h != CPS_H && (l->line & 3) == 3) {
        // 240 wide: 3 lines of 4 are shown; a dropped line keeps the numbering (video_wait)
        s_ring[s_ring_head % RING].line = 0xffff;
    } else {
        s_ring[s_ring_head % RING] = *l;
    }
    __dmb();
    s_ring_head++;
    __sev();
}

// the core is about to overwrite a palette / sprite buffer: lines 1..n must be rendered
static void in_ram(video_wait)(uint32_t n) {
    while ((int32_t) (s_lines_done - n) < 0) if (!snd_step()) __wfe();
}

// ---- sound: the chip writes of each line (core 0), synthesized on core 1 ----
#define SND_LINES 1024                  // ~4 frames of lines
#define SND_EVS 1024                    // when full, core 0 waits for core 1 (nothing is lost)
static uint8_t s_snd_line_n[SND_LINES];
static cps_snd_ev_t s_snd_ev[SND_EVS];
static volatile uint32_t s_sl_head, s_sl_tail, s_se_head, s_se_tail;

static void in_ram(on_events)(const cps_snd_ev_t *ev, int n) {
    while (s_sl_head - s_sl_tail >= SND_LINES || s_se_head - s_se_tail + (uint32_t) n > SND_EVS) __wfe();
    const uint32_t h = s_se_head;
    for (int i = 0; i < n; i++) s_snd_ev[(h + (uint32_t) i) % SND_EVS] = ev[i];
    s_snd_line_n[s_sl_head % SND_LINES] = (uint8_t) n;
    __dmb();
    s_se_head = h + (uint32_t) n;
    s_sl_head++;
    __sev();
}

// either core: synthesize one queued line; 0 if none, or if the other core is at it. Core 0 helps
// whenever it would wait (core 1 behind, end of frame); the lock keeps the lines in order.
static spin_lock_t *s_snd_lock;

static int in_ram(snd_step)() {
    if (s_sl_tail == s_sl_head || !spin_try_lock_unsafe(s_snd_lock)) return 0;
    if (s_sl_tail == s_sl_head) {
        spin_unlock_unsafe(s_snd_lock);
        return 0;
    }
    const int n = s_snd_line_n[s_sl_tail % SND_LINES];
    const uint32_t e = s_se_tail % SND_EVS;
    static cps_snd_ev_t tmp[256];
    const cps_snd_ev_t *ev = &s_snd_ev[e];
    if (e + (uint32_t) n > SND_EVS) {      // wraps: copy
        for (int i = 0; i < n; i++) tmp[i] = s_snd_ev[(e + (uint32_t) i) % SND_EVS];
        ev = tmp;
    }
    cps_snd_render_line(ev, n);
    __dmb();
    s_se_tail += (uint32_t) n;
    s_sl_tail++;
    spin_unlock_unsafe(s_snd_lock);
    __sev();
    return 1;
}

// synthesized samples (either core, one at a time) -> audio output (core 0, loop(): played straight from the ring)
#define AUDIO_RING 2048                 // stereo frames, power of two (64 ms, ~4 frames)
static int16_t s_audio_ring[AUDIO_RING * 2];
static volatile uint32_t s_ar_head, s_ar_tail;

static void in_ram(on_audio)(const int16_t *lr, int frames) {
    const uint32_t h = s_ar_head;
    const uint32_t room = AUDIO_RING - (h - s_ar_tail);
    if ((uint32_t) frames > room) frames = (int) room;      // core 0 is late: drop
    auto *dst = reinterpret_cast<uint32_t *>(s_audio_ring);
    const auto *src = reinterpret_cast<const uint32_t *>(lr);
    for (int i = 0; i < frames; i++) dst[(h + (uint32_t) i) & (AUDIO_RING - 1)] = src[i];
    __dmb();
    s_ar_head = h + (uint32_t) frames;
}

// play what core 1 synthesized (blocks while the output buffers are full); the ring part being
// played is released only afterwards, so core 1 doesn't overwrite it
static void in_ram(audio_play)(Audio *audio) {
    const uint32_t t = s_ar_tail;
    const uint32_t n = s_ar_head - t;
    if (!n) return;
    const uint32_t start = t & (AUDIO_RING - 1);
    const uint32_t first = n < AUDIO_RING - start ? n : AUDIO_RING - start;    // up to the wrap
    audio->play(&s_audio_ring[start * 2], (int) first);
    if (n > first) audio->play(s_audio_ring, (int) (n - first));
    __dmb();
    s_ar_tail = t + n;
}

// a line waiting for the LCD DMA: synthesize sound meanwhile (core 1 only: single consumer)
static void in_ram(lcd_idle)() {
    if (get_core_num() == 1) snd_step();
}

#ifdef MB_CPS2PICO
// ---- graphics read-ahead (cps2.h): two DMA channels read the listed blocks through the cache, so that they are
// there when core 1 draws them. "ctrl" gives the next address to "data", which reads 16 bytes to nowhere and
// starts "ctrl" again, until a null address (it starts nothing).
static int s_pf_ctrl = -1, s_pf_data;
static uint32_t s_pf_end;               // index of the null ending the blocks given to the DMA
static uint32_t s_pf_sink;

static __force_inline bool pf_stopped() {
    // in this order: once the null was read nothing moves any more
    return dma_hw->ch[s_pf_ctrl].read_addr == (uintptr_t) &cps2_pf_list[(s_pf_end + 1) % CPS2_PF_SIZE]
           && !dma_channel_is_busy((uint) s_pf_ctrl);
}

static void in_ram(pf_kick)() {
    const uint32_t start = s_pf_end + 1, head = cps2_pf_head;
    if (head == start || !pf_stopped()) return;     // still reading: with the next kick
    cps2_pf_list[head % CPS2_PF_SIZE] = 0;
    __dmb();
    s_pf_end = head;
    cps2_pf_head = head + 1;
    cps2_pf_limit = start + CPS2_PF_SIZE - 1;
    dma_hw->ch[s_pf_ctrl].al3_read_addr_trig = (uintptr_t) &cps2_pf_list[start % CPS2_PF_SIZE];
}

static void pf_init() {
    if (s_pf_ctrl >= 0) return;
    s_pf_ctrl = dma_claim_unused_channel(false);
    s_pf_data = dma_claim_unused_channel(false);
    if (s_pf_ctrl < 0 || s_pf_data < 0) {
        printf("CPS2: no DMA channel left, no read-ahead\r\n");
        if (s_pf_ctrl >= 0) dma_channel_unclaim((uint) s_pf_ctrl);
        s_pf_ctrl = -1;
        return;
    }
    dma_channel_config c = dma_channel_get_default_config((uint) s_pf_data);
    channel_config_set_write_increment(&c, false);
    channel_config_set_chain_to(&c, (uint) s_pf_ctrl);
    dma_channel_configure((uint) s_pf_data, &c, &s_pf_sink, nullptr, 4, false);
    c = dma_channel_get_default_config((uint) s_pf_ctrl);
    channel_config_set_write_increment(&c, false);
    channel_config_set_ring(&c, false, __builtin_ctz(sizeof(cps2_pf_list)));
    s_pf_end = 0;
    dma_channel_configure((uint) s_pf_ctrl, &c, &dma_hw->ch[s_pf_data].al3_read_addr_trig, &cps2_pf_list[1], 1, false);
    cps2_pf_head = 1;
    cps2_pf_limit = CPS2_PF_SIZE;
    cps2_pf_kick = pf_kick;
}
#endif

static volatile bool s_core1_run;
#ifdef RETROPICO_CPS2_STATS
static uint32_t s_core1_us;             // core 1 drawing
#endif

static void in_ram(core1_main)() {
    int buf = 0;
    while (s_core1_run) {
        // sound first: it must never run dry; the picture can wait
        while (snd_step()) {}
        if (s_ring_tail == s_ring_head) {
            __wfe();
            continue;
        }
        const cps_line_t *l = &s_ring[s_ring_tail % RING];
        const int y = l->line;
        if (y == 0xffff) {
            __dmb();
            s_ring_tail++;
            s_lines_done++;
            __sev();
            continue;
        }
        const uint16_t *pal;
#ifdef RETROPICO_CPS2_STATS
        const uint32_t r0 = time_us_32();
#endif
        const uint16_t *s = cps_render_line_pens(l, &pal);
#ifdef RETROPICO_CPS2_STATS
        s_core1_us += time_us_32() - r0;
#endif
#ifdef MB_CPS2PICO
        if (s_pf_ctrl >= 0) pf_kick();      // what was listed last, if the DMA was still busy
#endif
        Display *display = s_core->getDisplay();
        if (y == 0) {
            display->flush();   // previous frame's last line is on the wire
            display->setDisplayBounds((int16_t) ((s_disp_w - s_out_w) / 2), (int16_t) ((s_disp_h - s_out_h) / 2),
                                      (int16_t) s_out_w, (int16_t) s_out_h);
        }
        uint16_t *d = s_lcd_line[buf];      // the other one may still be on the wire
        buf ^= 1;
        scale_line(s, pal, d);
        // palette and pens used: the core may reuse them
        __dmb();
        s_ring_tail++;
        s_lines_done++;
        __sev();
        Osd::line(d, y, s_out_w);
        display->put(d, (uint32_t) s_out_w);
    }
    s_core->getDisplay()->flush();
    s_core1_run = true;     // acknowledge the stop
    while (true) __wfe();
}

static void core1_stop() {
    if (!s_core1_run) return;
    // everything queued done: lines drawn, sound synthesized
    while (s_ring_tail != s_ring_head || s_sl_tail != s_sl_head) snd_step();
    s_core1_run = false;
    __sev();
    while (!s_core1_run) tight_loop_contents();
    multicore_reset_core1();
#ifdef MB_CPS2PICO
    // the flash may be written next: no read left
    if (s_pf_ctrl >= 0) while (!pf_stopped()) tight_loop_contents();
#endif
    s_core1_run = false;
}

// flash writes (saves, config, "flash:" files) stop XIP: core 1 is stopped around them and
// restarted where it was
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
static void on_line(const cps_line_t *l) {
    static uint16_t out[320];
    if (s_out_h != CPS_H && (l->line & 3) == 3) return;
    const uint16_t *pal;
    const uint16_t *s = cps_render_line_pens(l, &pal);
    scale_line(s, pal, out);
    const int y = s_out_h != CPS_H ? l->line - l->line / 4 : l->line;
    s_core->getDisplay()->setCursor((int16_t) ((s_disp_w - s_out_w) / 2), (int16_t) ((s_disp_h - s_out_h) / 2 + y));
    s_core->getDisplay()->put(out, (uint32_t) s_out_w);
}

static void on_audio(const int16_t *lr, int frames) {
    if (s_audio_frames + frames > CPS_AUDIO_MAX_FRAMES) frames = CPS_AUDIO_MAX_FRAMES - s_audio_frames;
    if (frames <= 0) return;
    memcpy(&s_audio[s_audio_frames * 2], lr, (size_t) frames * 4);
    s_audio_frames += frames;
}
#endif

#ifdef MB_CPS2PICO
// ---- the pack's second part: from its file on the SD card to the PSRAM ----
static Io::File *s_ext_file;
static uint32_t s_sd_us;            // stats
#define SD_BUDGET_US 8000           // graphics reads per frame, at most (the sound queued covers it)

static int ext_read(uint32_t off, uint8_t *dst, uint32_t len) {
    // through an SRAM buffer: the SD driver stores each byte as it arrives, slow straight into the PSRAM
    static uint8_t __attribute__((aligned(4))) bounce[4096];
#ifdef PICO_BUILD
    const uint32_t t0 = time_us_32();
#endif
    int err = 0;
    while (len && !err) {
        const uint32_t n = len > sizeof(bounce) ? sizeof(bounce) : len;
        if (s_ext_file->read(off, n, reinterpret_cast<char *>(bounce)) != (int32_t) n) {
#ifdef PICO_BUILD
            static_cast<FIL *>(s_ext_file->getHandler())->err = 0;      // FatFs: the next reads may work
#endif
            err = 1;
            break;
        }
        memcpy(dst, bounce, n);
        off += n;
        dst += n;
        len -= n;
    }
#ifdef PICO_BUILD
    s_sd_us += time_us_32() - t0;
#endif
    return err;
}

#ifdef PICO_BUILD
static uint32_t in_ram(now_us)() { return time_us_32(); }
#endif

static bool store_setup(const cps_pack_t *h, uint32_t size, const std::string &path) {
    static cps2_store_t store;
    const uint32_t total = cps2_total(h);
    const bool ext = size < total;
    if (ext) {
        s_ext_file = new Io::File(path);
        if (!s_ext_file->isOpen() || s_ext_file->getLength() < total) {
            printf("CPS2: %s: missing or cut\r\n", path.c_str());
            return false;
        }
    }
#ifdef PICO_BUILD
    psram_reinit_timing();          // the PSRAM clock follows the (overclocked) system clock
    // all of the PSRAM but 128 KB, for the allocations that don't fit in the SRAM. The allocator rounds big blocks
    // up: what is really left is measured
    size_t n = __psram_largest_free_block() & ~(size_t) 0xffff;
    if (!ext && n > 0x10000) n = 0x10000;       // a pack all in flash: only the core's own block
    while (n >= 0x10000) {
        store.mem = static_cast<uint8_t *>(__psram_malloc(n));
        if (store.mem && __psram_largest_free_block() >= 0x20000) break;
        if (store.mem) __psram_free(store.mem);
        store.mem = nullptr;
        n -= 0x10000;
    }
    if (!store.mem) n = 0;
    store.size = (uint32_t) n;
    store.us = now_us;
#ifdef MB_SMALLOC
    store.fast_alloc = smalloc;     // (malloc would use the PSRAM when little SRAM is left)
#endif
    if (ext) {
        // FatFs fast seek: a cluster link map, so the random reads don't walk the FAT chain
        static DWORD clmt[128];
        auto *fp = static_cast<FIL *>(s_ext_file->getHandler());
        clmt[0] = sizeof(clmt) / sizeof(clmt[0]);
        fp->cltbl = clmt;
        if (f_lseek(fp, CREATE_LINKMAP) != FR_OK) {
            fp->cltbl = nullptr;
            printf("CPS2: %s is fragmented, reads will be slower\r\n", path.c_str());
        }
    }
#else
    store.size = total - (ext ? size : total) + 0x20000;
    store.mem = static_cast<uint8_t *>(malloc(store.size));
#endif
    store.read = ext_read;
    store.budget_us = SD_BUDGET_US;
    cps2_set_store(&store);
    printf("CPS2: %lu KB in flash, %lu KB on the SD card, %lu KB of PSRAM\r\n", (unsigned long) (size >> 10),
           (unsigned long) ((total - (ext ? size : total)) >> 10), (unsigned long) (store.size >> 10));
    return true;
}
#endif

CPSPico::CPSPico(const Display::Settings &displaySettings) : Core(displaySettings, Arcade) {
    s_core = this;
    s_disp_w = displaySettings.displaySize.x;
    s_disp_h = displaySettings.displaySize.y;
    // 384x224 scaled by 5/6 (320x224) or 5/8 x 3/4 (240x168)
    s_out_w = s_disp_w >= 320 ? 320 : 240;
    s_out_h = s_out_w == 320 ? CPS_H : CPS_H * 3 / 4;
#ifdef MB_CPS2PICO
    // 6 buffers (48 ms): graphics reads from the SD card can hold core 0 for a few milliseconds
    getAudio()->setup(CPS_AUDIO_RATE, 256, 2, 6);
#else
    // 4 output buffers of 256 frames (32 ms queued): the pool stays at 4 KB of the little RAM left
    getAudio()->setup(CPS_AUDIO_RATE, 256);
#endif
    getAudio()->setGain(1.5f);     // about the same loudness as the other cores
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
        printf("CPSPico: could not open %s for writing\r\n", path.c_str());
        return;
    }
    StateFile s{&file, 0};
    const int ret = cps_state_save(state_write, &s);
    printf("CPSPico: %s %s (%lu bytes)\r\n", ret ? "could not save state" : "state saved to",
           path.c_str(), (unsigned long) s.offset);
}

static void load_state(const std::string &path) {
    const Io::File file(path);
    if (!file.isOpen()) return;     // no state yet
    StateFile s{&file, 0};
    const int ret = cps_state_load(state_read, &s);
    printf("CPSPico: %s %s\r\n", ret == 0 ? "state loaded from" : "ignoring state (other game/version):",
           path.c_str());
    if (ret) cps_reset();
}

// ---- EEPROM / NVRAM (.srm: raw bytes) ----
static void load_nvram(const std::string &path) {
    uint32_t size = 0;
    uint8_t *nv = cps_nvram(&size);
    if (!nv || !size) return;
    const Io::File file(path);
    if (!file.isOpen()) return;
    const int32_t n = file.read(0, size, reinterpret_cast<char *>(nv));
    printf("CPSPico: nvram loaded from %s (%li bytes)\r\n", path.c_str(), (long) n);
}

static void save_nvram(const std::string &path) {
    uint32_t size = 0;
    const uint8_t *nv = cps_nvram(&size);
    if (!nv || !size) return;
    if (!writeSaveFile(path, nv, size)) {
        printf("CPSPico: could not save nvram to %s\r\n", path.c_str());
        return;
    }
    printf("CPSPico: nvram saved to %s\r\n", path.c_str());
}

bool CPSPico::loadRom(const Io::File &file) {
    printf("CPSPico::loadRom: %s\r\n", file.getName().c_str());
    m_romName = file.getName();
    m_sramPath = getSavesPath(Arcade) + "/" + Utility::removeExt(Utility::baseName(m_romName)) + ".srm";
    m_savePath = Utility::replace(m_sramPath, ".srm", ".sav");

#ifdef PICO_BUILD
    static const cps_audio_t audio = {CPS_AUDIO_RATE, on_audio, on_events};   // synthesized on core 1
    cps_video_wait = video_wait;
#else
    static const cps_audio_t audio = {CPS_AUDIO_RATE, on_audio, nullptr};     // synthesized inline
#endif
    cps_set_audio(&audio);
    const auto pack = reinterpret_cast<const uint8_t *>(file.getPtr());
#ifdef MB_CPS2PICO
    if (pack && memcmp(pack, "CPS2PAK2", 8) == 0
        && !store_setup(reinterpret_cast<const cps_pack_t *>(pack), file.getLength(),
                        getRomsPath(Arcade) + "/" + Utility::baseName(m_romName))) return false;
#endif
    const int err = pack ? cps_load(pack, file.getLength()) : -1;
#ifdef MB_CPS2PICO
    if (err) {
        printf("CPS2: could not load the pack (error %d)%s\r\n", err, err == -5 ? ": this game needs 8 MB of PSRAM" :
               err == -1 ? ": not a .cp2 pack, or an older one: make it with cps2pack.py" : "");
        return false;
    }
#endif
    if (err) {
        printf("CPSPico::loadRom: not a valid .cps pack (error %d): make one with cps1pack.py\r\n", err);
        return false;
    }
    cps_reset();
    printf("CPSPico: %s '%s'%s, %lu KB\r\n", cps_header()->name, cps_header()->title,
           (cps_header()->flags & CPS_F_QSOUND) ? " (QSound)" : "", (unsigned long) (file.getLength() >> 10));
    // EEPROM, then resume where the game was left (both saved by close())
    load_nvram(m_sramPath);
    if (resumeState()) load_state(m_savePath);
    setStateHandlers(save_state, load_state);     // in-game menu
    {
        uint32_t size = 0;
        const uint8_t *nv = cps_nvram(&size);
        s_save_watch.sync(nv, size);
    }

    getDisplay()->clear();
#ifdef PICO_BUILD
    getDisplay()->flush();
    st7789_idle = lcd_idle;
    if (!s_snd_lock) s_snd_lock = spin_lock_instance(spin_lock_claim_unused(true));
#ifdef MB_CPS2PICO
    pf_init();
#ifdef RETROPICO_CPS2_STATS
    cps_cycles = now_us;
#endif
#endif
    s_core1_run = true;
    multicore_reset_core1();
    multicore_launch_core1(core1_main);
    io_flash_set_core1_pause(core1_flash_pause, core1_flash_resume);
#endif
    return true;
}

#if defined(RETROPICO_CPS2_STATS) && defined(PICO_BUILD)
// every 10 s: time per frame, SD card reads, flash / PSRAM cache
static void stats(uint32_t emu) {
    static uint32_t frames, emu_us;
    static cps2_store_stats_t prev;
    emu_us += emu;
    if (++frames < 600) return;
    const cps2_store_stats_t &n = cps2_store_stats;
    const uint32_t hit = xip_ctrl_hw->ctr_hit, acc = xip_ctrl_hw->ctr_acc;
    printf("CPS2: core 0 %.2f ms/frame (sd %.2f), core 1 drawing %.2f ms/frame; %.2f pages read/frame, %lu put off; "
           "cache hits %.2f%%, %lu misses/frame\r\n", emu_us / 600000.0, s_sd_us / 600000.0, s_core1_us / 600000.0,
           (n.pages - prev.pages) / 600.0, (unsigned long) (n.late - prev.late),
           acc ? 100.0 * hit / acc : 0.0, (unsigned long) ((acc - hit) / 600));
    printf("CPS2: core 1 ms/frame: scroll 1 %.2f, scroll 2 %.2f, scroll 3 %.2f, sprites %.2f, sprite lists %.2f; "
           "sound (both cores) %.2f\r\n", cps_prof[3] / 600000.0, cps_prof[4] / 600000.0, cps_prof[5] / 600000.0,
           cps_prof[6] / 600000.0, cps_prof[7] / 600000.0, cps_prof[2] / 600000.0);
    memset(cps_prof, 0, sizeof(cps_prof));
    prev = n;
    xip_ctrl_hw->ctr_hit = xip_ctrl_hw->ctr_acc = 0;
    frames = emu_us = s_sd_us = s_core1_us = 0;
}
#endif

bool in_ram(CPSPico::loop)() {
    if (!Core::loop()) {
#ifdef PICO_BUILD
        core1_stop();   // before anything writes to flash (config, saves)
#endif
        return false;
    }

    // retropico A -> button 1, B -> button 2, SELECT -> coin (SELECT + START quits)
    const uint16_t buttons = getInput()->getButtons();
    uint32_t pad = 0;
    if (buttons & Input::Button::UP) pad |= CPS_UP;
    if (buttons & Input::Button::DOWN) pad |= CPS_DOWN;
    if (buttons & Input::Button::LEFT) pad |= CPS_LEFT;
    if (buttons & Input::Button::RIGHT) pad |= CPS_RIGHT;
#ifdef MB_CPS2PICO
    // SELECT + A -> button 3, SELECT + B -> button 4. 6 button games: A / B -> light punch / kick, with SELECT the
    // heavy ones. SELECT alone -> coin, inserted when it is released (START + SELECT is the in-game menu)
    static bool select_held, select_used;
    static int coin_frames;
    static Clock select_clock;      // since SELECT was last seen held
    const bool six = cps_header()->kludge == 1;
    if (buttons & Input::Button::SELECT) {
        if (!select_held) select_used = false;
        select_held = true;
        select_clock.restart();
        if (buttons & Input::Button::B1) pad |= CPS_B3;
        if (buttons & Input::Button::B2) pad |= six ? CPS_B6 : CPS_B4;
        if (buttons & (Input::Button::B1 | Input::Button::B2)) select_used = true;
    } else {
        if (buttons & Input::Button::B1) pad |= CPS_B1;
        if (buttons & Input::Button::B2) pad |= six ? CPS_B4 : CPS_B2;
        // (a longer gap: the in-game menu was opened, not a coin)
        if (select_held && !select_used && select_clock.getElapsedTime().asMilliseconds() < 150) coin_frames = 6;
        select_held = false;
    }
    if (coin_frames) {
        coin_frames--;
        pad |= CPS_COIN;
    }
#else
    if (buttons & Input::Button::B1) pad |= CPS_B1;
    if (buttons & Input::Button::B2) pad |= CPS_B2;
    if (buttons & Input::Button::SELECT) pad |= CPS_COIN;
#endif
    if (buttons & Input::Button::START) pad |= CPS_START;
    cps_set_pad(0, pad);

#ifdef PICO_BUILD
    // pacing: a deadline per frame (the sound comes from core 1, a frame or so behind, so play()
    // alone can't pace); play() blocking when the output is full absorbs the drift between the
    // two clocks. Auto frameskip: skip the next render once more than half a frame late.
    static uint64_t deadline;
    static bool late, render = true;
    const uint32_t frame_us = cps_frame_us();
    if (!deadline) deadline = time_us_64() + frame_us;
    render = !(frameskip() && late && render);
#ifdef RETROPICO_CPS2_STATS
    const uint32_t e0 = time_us_32();
#endif
    cps_run_frame(render, on_line);
#ifdef RETROPICO_CPS2_STATS
    stats(time_us_32() - e0);
#endif
    if (render) frameDrawn();       // pictures drawn (fps: frames emulated)
    static uint64_t t_last;     // the previous frame's end
    const uint64_t t = time_us_64();
    if (t < deadline) {
        while (time_us_64() < deadline) snd_step();     // spare time: help with the sound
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
    audio_play(getAudio());
#else
    s_audio_frames = 0;
    cps_run_frame(1, on_line);
    if (getOverlay()->isVisible()) getOverlay()->onDraw({});
    getDisplay()->flip();
    frameDrawn();
    // EEPROM / NVRAM: written a few seconds after the game changed it (not only when quitting)
    {
        uint32_t size = 0;
        const uint8_t *nv = cps_nvram(&size);
        if (s_save_watch.poll(nv, size)) save_nvram(m_sramPath);
    }

    if (s_audio_frames) getAudio()->play(s_audio, s_audio_frames);
#endif

    return true;
}

void CPSPico::close() {
    printf("CPSPico::close()\r\n");
#ifdef PICO_BUILD
    core1_stop();   // every queued line drawn and sound synthesized: the state is complete
    io_flash_set_core1_pause(nullptr, nullptr);
    st7789_idle = nullptr;
#endif
    save_nvram(m_sramPath);
    save_state(m_savePath);
}
