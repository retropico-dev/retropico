//
// neopico (SNK Neo Geo AES) arcade core for retropico (RP2350 and Linux only)
//
// A standalone arcade core: built as sd:/cores/neo.bin, written to the arcade bank by the UI when a
// .neo game is launched.
//
// Games come from external/cores/neopico/tools/neopack.py (MAME's neogeo.zip + the game set). A
// game that fits the flash file system is one game.neo, copied there by the UI like any rom and
// read in place: no PSRAM needed. A bigger one (Metal Slug, Metal Slug 2) has two parts, one file:
//   flash part  the graphics (~13 MB): the UI copies only this part to the flash file system.
//   game.nev    program, BIOS, Z80 program, samples and the sprites that do not fit the flash,
//               appended at ext_off (older packs: a separate game.nev): read here from the file on
//               the SD card (sd:/roms/arcade) into the PSRAM. What doesn't all fit is cached:
//               - samples: 2 KB lines; a sample starting to play (hint from the core) queues its
//                 missing lines, read at the end of each frame (a line not there yet is silence);
//               - sprites: 2 KB pages; at each picture's snapshot the core asks for the pages it
//                 may draw from, the missing ones are read before core 1 draws (the machine holds).
//
// Pico (the core's split mode):
//   core 0: 68000 + Z80 (neo_run_frame). At line 16 it hands the frame's picture over (VRAM and
//           palette snapshot), at the end the frame's YM2610 writes.
//   core 1: synthesizes the handed-over sound first (it must not run dry), then renders the
//           snapshot line by line (320 pixels: the middle 240 on a 240 wide display) and streams
//           them to the LCD (direct draw, no frame buffer).
//   The samples go back to core 0 through a ring, for the audio output (32 kHz).
// Linux: lines are drawn inline and flipped at the end of the frame; sound is synthesized inline.
//

#include "platform.h"
#include "neopico.h"
#include "retropico_osd.h"
#include "retropico_save.h"

extern "C" {
#include "neo.h"
}

#ifdef PICO_BUILD
#include "hardware/dma.h"
#include "hardware/structs/xip_ctrl.h"
#include "pico/multicore.h"
#include "hardware/sync.h"
#include "st7789.h"
extern "C" {
#include "psram.h"
#include "ff.h"
}
#endif

using namespace retropico;
using namespace p2d;

#define NEO_RATE 32000
#define NEO_AUDIO_MAX_FRAMES 1024       // per emulated frame (~540)

static NeoPico *s_core;
static SaveWatch s_save_watch;
static SaveWriter s_save_writer;
static uint8_t *s_backup;           // arcade (MVS) battery-backed RAM, 64 KB (PSRAM): saved as game.srm

static void backup_alloc() {
#ifdef PICO_BUILD
    s_backup = static_cast<uint8_t *>(__psram_malloc(0x10000));  // no PSRAM: console mode
#else
    static uint8_t ram[0x10000];
    s_backup = ram;
#endif
    if (s_backup) memset(s_backup, 0, 0x10000);
}

static void load_backup(const std::string &path) {
    const Io::File file(path);
    if (!s_backup || !file.isOpen()) return;
    const int32_t n = file.read(0, 0x10000, reinterpret_cast<char *>(s_backup));
    printf("NeoPico: backup RAM loaded from %s (%li bytes)\r\n", path.c_str(), (long) n);
}

static void save_backup(const std::string &path) {
    if (!s_backup) return;
    if (writeSaveFile(path, s_backup, 0x10000)) printf("NeoPico: backup RAM saved to %s\r\n", path.c_str());
    else printf("NeoPico: could not save the backup RAM to %s\r\n", path.c_str());
}

// while the game runs: the changed blocks only, one per frame
static void save_step() {
    if (!s_save_writer.step()) return;
    if (s_save_writer.ok()) printf("NeoPico: backup RAM saved (%lu KB changed)\r\n", (unsigned long) s_save_writer.written() / 1024);
    else printf("NeoPico: could not save the backup RAM\r\n");
}

static int s_disp_w, s_disp_h, s_out_w, s_crop;
static uint8_t *s_nev;                  // game.nev in RAM (PSRAM on the Pico)

// ---- game.nev ----
static uint32_t s_ext_base;             // game.nev's offset in its file (appended to game.neo: ext_off)
static std::string nev_path(const std::string &rom) {
    return Core::getRomsPath(Core::Arcade) + "/" + Utility::removeExt(Utility::baseName(rom)) + ".nev";
}

static bool read_file(const Io::File &f, uint32_t off, uint8_t *dst, uint32_t len) {
    // through an SRAM buffer: the SD driver stores each byte as it arrives, which is slow and was
    // unreliable straight into the PSRAM; one memcpy per 4 KB is fast
    static uint8_t bounce[4096];
    while (len) {
        const uint32_t n = len > sizeof(bounce) ? sizeof(bounce) : len;
        if (f.read(off, n, reinterpret_cast<char *>(bounce)) != (int32_t) n) return false;
        memcpy(dst, bounce, n);
        off += n;
        dst += n;
        len -= n;
    }
    return true;
}

#ifndef PICO_BUILD
static int16_t s_audio[NEO_AUDIO_MAX_FRAMES * 2];
static int s_audio_frames;
#endif

#ifdef PICO_BUILD
// ---- samples: a cache of 2 KB lines in PSRAM, backed by game.nev on the SD card ----
#define LINE 2048
static uint64_t s_spr_read_us;              // stats: time spent reading sprite pages from the SD card
static uint64_t s_adpcm_read_us;            // stats: time spent reading sample lines from the SD card
#define NONE 0xffff
#define QUEUE 1024
static Io::File *s_nev_file;
static uint32_t s_store_off, s_store_size;  // samples in game.nev
static uint8_t *s_cache;
static uint32_t s_nlines, s_nslots, s_hand;
static uint16_t *s_line_slot, *s_slot_line;
static uint8_t *s_slot_ref, *s_queued;
static uint16_t s_queue[QUEUE];
static uint32_t s_q_head, s_q_tail;         // core 0 only
static uint32_t s_misses, s_loaded;

// core 1 (sound synthesis): block b of the samples, or nullptr if its line isn't loaded
static const uint8_t *in_ram(adpcm_fetch)(uint32_t b) {
    const uint32_t line = b >> 3;
    const uint16_t slot = line < s_nlines ? s_line_slot[line] : (uint16_t) NONE;
    if (slot == NONE) {
        s_misses++;
        return nullptr;
    }
    s_slot_ref[slot] = 1;
    return s_cache + slot * LINE + (b & 7) * 256;
}

// core 0 (a sample starts): queue its missing lines, in play order
static void in_ram(adpcm_hint)(uint32_t start, uint32_t end) {
    uint32_t n;
    const uint16_t *map = neo_adpcm_map(&n);
    uint32_t last = ~0u;
    for (uint32_t b = start >> 8; b <= end >> 8 && b < n; b++) {
        const uint32_t line = map[b] >> 3;
        if (line == last) continue;
        last = line;
        if (s_line_slot[line] != NONE || s_queued[line] || s_q_head - s_q_tail >= QUEUE) continue;
        s_queued[line] = 1;
        s_queue[s_q_head++ % QUEUE] = (uint16_t) line;
    }
}

// FatFs marks the file broken after a disk error and then refuses every read on it: the streaming
// would stop for good (missing sprites, silent samples). The SD driver already retried: clear it,
// the next request tries again.
static void nev_clear_error() {
    static_cast<FIL *>(s_nev_file->getHandler())->err = 0;
}

// core 0, while core 1 doesn't synthesize: read queued lines, for up to budget_us
static void adpcm_service(uint32_t budget_us) {
    const uint32_t t0 = time_us_32();
    while (s_q_tail != s_q_head && time_us_32() - t0 < budget_us) {
        const uint16_t line = s_queue[s_q_tail++ % QUEUE];
        s_queued[line] = 0;
        if (s_line_slot[line] != NONE) continue;
        while (s_slot_ref[s_hand]) {            // clock: lines played lately get a second chance
            s_slot_ref[s_hand] = 0;
            s_hand = (s_hand + 1) % s_nslots;
        }
        const uint32_t slot = s_hand;
        s_hand = (s_hand + 1) % s_nslots;
        if (s_slot_line[slot] != NONE) s_line_slot[s_slot_line[slot]] = NONE;
        s_slot_line[slot] = NONE;
        const uint32_t off = line * LINE;
        const uint32_t len = s_store_size - off < LINE ? s_store_size - off : LINE;
        // through an SRAM buffer: the SD driver stores byte by byte, slow straight into the PSRAM
        static uint8_t __attribute__((aligned(4))) buf[LINE];
        const uint64_t r0 = time_us_64();
        const bool ok = s_nev_file->read(s_ext_base + s_store_off + off, len, reinterpret_cast<char *>(buf)) == (int32_t) len;
        if (ok) memcpy(s_cache + slot * LINE, buf, len);
        else nev_clear_error();
        s_adpcm_read_us += time_us_64() - r0;
        if (!ok) continue;
        s_slot_line[slot] = line;
        s_line_slot[line] = (uint16_t) slot;
        s_slot_ref[slot] = 1;
        s_loaded++;
    }
}

// ---- sprites: a cache of 2 KB pages in PSRAM, backed by game.nev on the SD card ----
#define SPR_CACHE_MAX (4u << 20)     // the rest of the PSRAM caches samples (their reads are off the emulation path)
static uint32_t s_sprx_off, s_spr_pages, s_spr_slots, s_spr_hand, s_spr_frame, s_spr_loads;
static uint8_t *s_spr_cache;
static uint16_t *s_spr_slot, *s_spr_page;  // page -> slot, slot -> page (NONE: empty)
static uint32_t *s_spr_stamp;              // slot: the last picture that asked for it

// core 1 (drawing): page pg, or nullptr (its rows are left out)
static const uint8_t *in_ram(spr_fetch)(uint32_t pg) {
    const uint16_t slot = s_spr_slot[pg];
    return slot == NONE ? nullptr : s_spr_cache + (uint32_t) slot * NEO_SPR_PAGE;
}

// core 0, at the picture's snapshot (core 1 doesn't draw): the page is read now if missing; a slot
// asked for by this picture is never given up
static void spr_need(uint32_t pg) {
    uint16_t slot = s_spr_slot[pg];
    if (slot == NONE) {
        uint32_t tries = 0;
        while (s_spr_stamp[s_spr_hand] == s_spr_frame && tries++ < s_spr_slots)
            s_spr_hand = (s_spr_hand + 1) % s_spr_slots;
        if (tries > s_spr_slots) return;        // the picture needs more than the cache: pop-ins
        slot = (uint16_t) s_spr_hand;
        s_spr_hand = (s_spr_hand + 1) % s_spr_slots;
        if (s_spr_page[slot] != NONE) s_spr_slot[s_spr_page[slot]] = NONE;
        s_spr_page[slot] = NONE;
        uint8_t *dst = s_spr_cache + (uint32_t) slot * NEO_SPR_PAGE;
        // through an SRAM buffer: the SD driver stores byte by byte, slow straight into the PSRAM
        static uint8_t __attribute__((aligned(4))) page[NEO_SPR_PAGE];
        const uint64_t t0 = time_us_64();
        const bool ok = s_nev_file->read(s_ext_base + s_sprx_off + pg * NEO_SPR_PAGE, NEO_SPR_PAGE,
                                         reinterpret_cast<char *>(page)) == (int32_t) NEO_SPR_PAGE;
        if (ok) memcpy(dst, page, NEO_SPR_PAGE);
        else nev_clear_error();
        s_spr_read_us += time_us_64() - t0;
        if (!ok) return;
        s_spr_page[slot] = (uint16_t) pg;
        s_spr_slot[pg] = slot;
        s_spr_loads++;
    }
    s_spr_stamp[slot] = s_spr_frame;
}

static bool spr_cache_init(uint8_t *mem, uint32_t bytes) {
    s_spr_cache = mem;
    s_spr_slots = bytes / NEO_SPR_PAGE;
    if (s_spr_slots > NONE - 1) s_spr_slots = NONE - 1;
    s_spr_slot = static_cast<uint16_t *>(malloc(s_spr_pages * 2));
    s_spr_page = static_cast<uint16_t *>(malloc(s_spr_slots * 2));
    s_spr_stamp = static_cast<uint32_t *>(calloc(s_spr_slots, 4));
    if (!s_spr_slot || !s_spr_page || !s_spr_stamp || s_spr_slots < 64) return false;
    memset(s_spr_slot, 0xff, s_spr_pages * 2);
    memset(s_spr_page, 0xff, s_spr_slots * 2);
    s_spr_frame = 1;
    neo_spr_fetch = spr_fetch;
    neo_spr_need = spr_need;
    return true;
}

// ---- core 1: sound and picture of the frames handed over by core 0 ----
static volatile uint8_t s_snd_pending, s_vid_pending;
static volatile bool s_core1_run;
static volatile uint32_t s_core1_video_us, s_core1_frames;  // stats: core 1 time per drawn picture
static uint16_t __attribute__((aligned(4))) s_lcd_line[2][NEO_W];

static uint32_t s_wait_snd_us, s_wait_vid_us;   // stats: core 0 waiting for core 1

static void in_ram(split_wait)(int what) {
    const uint32_t w0 = time_us_32();
    if (what == NEO_SPLIT_SOUND) {
        while (s_snd_pending) __wfe();
        s_wait_snd_us += time_us_32() - w0;
        if (s_nev_file) adpcm_service(3000);     // core 1 isn't synthesizing: lines may move
    } else {
        while (s_vid_pending) {
            __wfe();
        }
        s_wait_vid_us += time_us_32() - w0;
        s_spr_frame++;          // a new picture: its scan follows (spr_need)
    }
}

// the sound goes to core 1, unless it is still drawing: then core 0 synthesizes it right away
// frameskip active (a frame skipped lately): core 0 is the limit and core 1 draws only every other
// frame, so it has time for the sound too, between lines (core1_sound). Otherwise (every frame drawn,
// core 1 busy) core 0 synthesizes the sound while core 1 draws.
static volatile bool s_skipping;

static void in_ram(split_go)(int what) {
    if (what == NEO_SPLIT_SOUND && s_vid_pending && !s_skipping) {
        neo_output_sound();
        return;
    }
    __dmb();
    if (what == NEO_SPLIT_SOUND) s_snd_pending = 1;
    else s_vid_pending = 1;
    __sev();
}

static void in_ram(core1_sound)() {
    if (!s_snd_pending) return;
    neo_output_sound();
    __dmb();
    s_snd_pending = 0;
    __sev();
}

// ---- graphics read-ahead (neo.h): two DMA channels read the listed blocks through the cache, so that they are
// there when core 1 draws them. "ctrl" gives the next address to "data", which reads 16 bytes to nowhere and
// starts "ctrl" again, until a null address (it starts nothing).
static int s_pf_ctrl = -1, s_pf_data;
static uint32_t s_pf_end;               // index of the null ending the blocks given to the DMA
static uint32_t s_pf_sink;

static __force_inline bool pf_stopped() {
    // in this order: once the null was read nothing moves any more
    return dma_hw->ch[s_pf_ctrl].read_addr == (uintptr_t) &neo_pf_list[(s_pf_end + 1) % NEO_PF_SIZE]
           && !dma_channel_is_busy((uint) s_pf_ctrl);
}

static void in_ram(pf_kick)() {
    const uint32_t start = s_pf_end + 1, head = neo_pf_head;
    if (head == start || !pf_stopped()) return;     // still reading: with the next kick
    neo_pf_list[head % NEO_PF_SIZE] = 0;
    __dmb();
    s_pf_end = head;
    neo_pf_head = head + 1;
    neo_pf_limit = start + NEO_PF_SIZE - 1;
    dma_hw->ch[s_pf_ctrl].al3_read_addr_trig = (uintptr_t) &neo_pf_list[start % NEO_PF_SIZE];
}

static void pf_init() {
    if (s_pf_ctrl >= 0) return;
    s_pf_ctrl = dma_claim_unused_channel(false);
    s_pf_data = dma_claim_unused_channel(false);
    if (s_pf_ctrl < 0 || s_pf_data < 0) {
        printf("NeoPico: no DMA channel left, no read-ahead\r\n");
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
    channel_config_set_ring(&c, false, __builtin_ctz(sizeof(neo_pf_list)));
    s_pf_end = 0;
    dma_channel_configure((uint) s_pf_ctrl, &c, &dma_hw->ch[s_pf_data].al3_read_addr_trig, &neo_pf_list[1], 1, false);
    neo_pf_head = 1;
    neo_pf_limit = NEO_PF_SIZE;
    neo_pf_kick = pf_kick;
}

// a line waiting for the LCD DMA: synthesize sound meanwhile (core 1 only)
static void in_ram(lcd_idle)() {
    if (get_core_num() == 1) core1_sound();
}

static void in_ram(core1_main)() {
    int buf = 0;
    Display *display = s_core->getDisplay();
    while (s_core1_run) {
        core1_sound();
        if (!s_vid_pending) {
            __wfe();
            continue;
        }
        const uint32_t v0 = time_us_32();
        display->flush();
        display->setDisplayBounds((int16_t) ((s_disp_w - s_out_w) / 2), (int16_t) ((s_disp_h - NEO_H) / 2),
                                  (int16_t) s_out_w, (int16_t) NEO_H);
        for (int y = 0; y < NEO_H; y++) {
            core1_sound();
            uint16_t *d = s_lcd_line[buf];      // the other one may still be on the wire
            buf ^= 1;
            neo_output_line(y, d);
            d += s_crop;
            Osd::line(d, y, s_out_w);
            display->put(d, (uint32_t) s_out_w);
        }
        if (s_pf_ctrl >= 0) while (!pf_stopped()) tight_loop_contents();    // core 0 may move pages now
        s_core1_video_us += time_us_32() - v0;
        s_core1_frames++;
        __dmb();
        s_vid_pending = 0;
        __sev();
    }
    display->flush();
    s_core1_run = true;     // acknowledge the stop
    while (true) __wfe();
}

static void core1_stop() {
    if (!s_core1_run) return;
    while (s_snd_pending || s_vid_pending) tight_loop_contents();
    s_core1_run = false;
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

// synthesized samples (core 1) -> audio output (core 0)
#define AUDIO_RING 2048                 // stereo frames, power of two
static int16_t s_audio_ring[AUDIO_RING * 2];
static volatile uint32_t s_ar_head, s_ar_tail;

static void in_ram(on_audio)(const int16_t *lr, int frames) {
    const uint32_t h = s_ar_head;
    const uint32_t room = AUDIO_RING - (h - s_ar_tail);
    if ((uint32_t) frames > room) frames = (int) room;
    auto *dst = reinterpret_cast<uint32_t *>(s_audio_ring);
    const auto *src = reinterpret_cast<const uint32_t *>(lr);
    for (int i = 0; i < frames; i++) dst[(h + (uint32_t) i) & (AUDIO_RING - 1)] = src[i];
    __dmb();
    s_ar_head = h + (uint32_t) frames;
}

static void in_ram(audio_play)(Audio *audio) {
    const uint32_t t = s_ar_tail;
    const uint32_t n = s_ar_head - t;
    if (!n) return;
    const uint32_t start = t & (AUDIO_RING - 1);
    const uint32_t first = n < AUDIO_RING - start ? n : AUDIO_RING - start;
    // never waits for the output: what doesn't fit now stays in the ring for the next frame
    uint32_t took = (uint32_t) audio->playSome(&s_audio_ring[start * 2], (int) first);
    if (took == first && n > first) took += (uint32_t) audio->playSome(s_audio_ring, (int) (n - first));
    __dmb();
    s_ar_tail = t + took;
}

// game.nev into the PSRAM: everything if it fits, else program/BIOS/Z80, then the sprite and sample
// caches (each section that fits stays whole)
static int load_nev(const neo_pack_t *h, const std::string &path, uint32_t *ext_size) {
    psram_reinit_timing();      // the PSRAM clock follows the (overclocked) system clock
    size_t psize = __psram_largest_free_block();
    printf("NeoPico: PSRAM %lu KB (largest block %lu KB)\r\n", (unsigned long) (__psram_size >> 10),
           (unsigned long) (psize >> 10));
    if (!psize) return -1;
    const uint32_t sprx_size = h->spr_split ? h->sec[NEO_SEC_SPRX].size : 0;
    s_store_off = h->sec[NEO_SEC_ADPCM].off & ~NEO_EXT;
    s_store_size = h->sec[NEO_SEC_ADPCM].size;
    s_sprx_off = h->sec[NEO_SEC_SPRX].off & ~NEO_EXT;
    s_spr_pages = (sprx_size + NEO_SPR_PAGE - 1) / NEO_SPR_PAGE;
    const uint32_t samples_end = s_store_off + s_store_size;
    const uint32_t total = sprx_size ? s_sprx_off + sprx_size : samples_end;
    // TLSF rounds a big request up to its next size class (~1/32 of the size), so the largest free
    // block itself can't be allocated: take a little less, in 64 KB steps, until it succeeds
    psize &= ~(size_t) 0xffff;
    // a streamed game: its tables (and the files, save buffers... opened later) come from malloc, which uses
    // the PSRAM left here once the SRAM is full. The biggest games need more than the rounding leaves.
    uint32_t want = 0;
    if (total > psize) {
        const uint32_t lines = (s_store_size + LINE - 1) / LINE;
        const uint32_t need = s_spr_pages * 2 + s_spr_pages / 8 + (sprx_size ? SPR_CACHE_MAX / NEO_SPR_PAGE * 6 : 0)
                              + (lines + psize / LINE) * 3 + 0x6000;
        const int32_t sram = (int32_t) (Utility::getTotalHeap() - Utility::getUsedHeap()) - 10 * 1024;
        want = sram > 0 ? (need > (uint32_t) sram ? need - (uint32_t) sram : 0) : need;
    }
    // what is really left is measured: the block taken is rounded up too (8000 KB takes 8064)
    while (psize >= 0x10000) {
        s_nev = static_cast<uint8_t *>(__psram_malloc(psize));
        if (s_nev && __psram_largest_free_block() >= want) break;
        if (s_nev) __psram_free(s_nev);
        s_nev = nullptr;
        psize -= 0x10000;
    }
    if (!s_nev) return -1;
    printf("NeoPico: %lu KB of PSRAM allocated, %lu KB left (%lu wanted)\r\n", (unsigned long) (psize >> 10),
           (unsigned long) (__psram_largest_free_block() >> 10), (unsigned long) (want >> 10));
    s_nev_file = new Io::File(path);
    if (!s_nev_file->isOpen()) return -2;
    // FatFs fast seek: a cluster link map, so the streaming's random reads don't walk the FAT chain
    static DWORD s_clmt[128];
    auto *fp = static_cast<FIL *>(s_nev_file->getHandler());
    s_clmt[0] = sizeof(s_clmt) / sizeof(s_clmt[0]);
    fp->cltbl = s_clmt;
    if (f_lseek(fp, CREATE_LINKMAP) != FR_OK) {
        fp->cltbl = nullptr;        // too fragmented for the table: plain seeks
        printf("NeoPico: %s is fragmented, streaming reads will be slower\r\n", path.c_str());
    }
    if (s_nev_file->getLength() < s_ext_base + total) return -3;
    if (total <= psize) {           // all in PSRAM: no streaming
        if (!read_file(*s_nev_file, s_ext_base, s_nev, total)) return -4;
        delete s_nev_file;
        s_nev_file = nullptr;
        *ext_size = total;
        return 0;
    }
    const uint32_t spr_cache = sprx_size < SPR_CACHE_MAX ? (s_spr_pages * NEO_SPR_PAGE) : SPR_CACHE_MAX;
    if (samples_end + LINE + spr_cache <= psize) {
        // samples whole, then the sprite cache (the rest of the PSRAM)
        if (!read_file(*s_nev_file, s_ext_base, s_nev, samples_end)) return -4;
        const uint32_t c = (samples_end + LINE - 1) & ~(uint32_t) (LINE - 1);
        if (!spr_cache_init(s_nev + c, (uint32_t) psize - c)) return -5;
        *ext_size = samples_end;
        printf("NeoPico: sprites %lu KB streamed through a %lu KB cache\r\n",
               (unsigned long) (sprx_size >> 10), (unsigned long) ((psize - c) >> 10));
        return 0;
    }
    // program, BIOS, Z80 (older packs only: now in flash); the sprite cache (if any); the samples' cache in the rest
    uint32_t cache_off = (s_store_off + LINE - 1) & ~(uint32_t) (LINE - 1);
    if (sprx_size) {
        if (cache_off + spr_cache + 16 * LINE > psize) return -5;
        if (!spr_cache_init(s_nev + cache_off, spr_cache)) return -5;
        cache_off += spr_cache;
        printf("NeoPico: sprites %lu KB streamed through a %lu KB cache\r\n",
               (unsigned long) (sprx_size >> 10), (unsigned long) (spr_cache >> 10));
    }
    if (cache_off + 16 * LINE > psize) return -5;
    s_cache = s_nev + cache_off;
    s_nslots = (uint32_t) ((psize - cache_off) / LINE);
    s_nlines = (s_store_size + LINE - 1) / LINE;
    if (s_nslots > NONE - 1) s_nslots = NONE - 1;
    s_line_slot = static_cast<uint16_t *>(malloc(s_nlines * 2));
    s_slot_line = static_cast<uint16_t *>(malloc(s_nslots * 2));
    s_slot_ref = static_cast<uint8_t *>(calloc(s_nslots, 1));
    s_queued = static_cast<uint8_t *>(calloc(s_nlines, 1));
    if (!s_line_slot || !s_slot_line || !s_slot_ref || !s_queued) return -5;
    // program, BIOS, Z80, then the first lines of samples (most of them: they are in first-use order)
    if (!read_file(*s_nev_file, s_ext_base, s_nev, s_store_off)) return -4;
    const uint32_t pre = s_nslots * LINE < s_store_size ? s_nslots * LINE : s_store_size;
    if (!read_file(*s_nev_file, s_ext_base + s_store_off, s_cache, pre)) return -4;
    for (uint32_t l = 0; l < s_nlines; l++) s_line_slot[l] = l < s_nslots ? (uint16_t) l : (uint16_t) NONE;
    for (uint32_t s = 0; s < s_nslots; s++) s_slot_line[s] = s < s_nlines ? (uint16_t) s : (uint16_t) NONE;
    s_hand = 0;
    s_q_head = s_q_tail = 0;
    neo_adpcm_fetch = adpcm_fetch;
    neo_adpcm_hint = adpcm_hint;
    *ext_size = s_store_off;
    printf("NeoPico: samples %lu KB, %lu KB cached in PSRAM, the rest streamed\r\n",
           (unsigned long) (s_store_size >> 10), (unsigned long) (pre >> 10));
    return 0;
}
#else
static void on_line(int y, const uint16_t *px) {
    s_core->getDisplay()->setCursor((int16_t) ((s_disp_w - s_out_w) / 2), (int16_t) ((s_disp_h - NEO_H) / 2 + y));
    s_core->getDisplay()->put(px + s_crop, (uint32_t) s_out_w);
}

static void on_audio(const int16_t *lr, int frames) {
    if (s_audio_frames + frames > NEO_AUDIO_MAX_FRAMES) frames = NEO_AUDIO_MAX_FRAMES - s_audio_frames;
    if (frames <= 0) return;
    memcpy(&s_audio[s_audio_frames * 2], lr, (size_t) frames * 4);
    s_audio_frames += frames;
}

static int load_nev(const neo_pack_t *h, const std::string &path, uint32_t *ext_size) {
    const Io::File f(path);
    if (!f.isOpen()) return -2;
    uint32_t total = (h->sec[NEO_SEC_ADPCM].off & ~NEO_EXT) + h->sec[NEO_SEC_ADPCM].size;
    if (h->spr_split && h->sec[NEO_SEC_SPRX].size)
        total = (h->sec[NEO_SEC_SPRX].off & ~NEO_EXT) + h->sec[NEO_SEC_SPRX].size;
    if (f.getLength() < s_ext_base + total) return -3;
    s_nev = static_cast<uint8_t *>(malloc(total));
    if (!s_nev || !read_file(f, s_ext_base, s_nev, total)) return -4;
    *ext_size = total;
    return 0;
}
#endif

NeoPico::NeoPico(const Display::Settings &displaySettings) : Core(displaySettings, Arcade) {
    s_core = this;
    s_disp_w = displaySettings.displaySize.x;
    s_disp_h = displaySettings.displaySize.y;
    // 6 buffers (48 ms): while frames are skipped, core 1 synthesizes two frames of sound at once
    getAudio()->setup(NEO_RATE, 256, 2, 6);
    getAudio()->setGain(1.25f);     // about the same loudness as the other cores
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
        printf("NeoPico: could not open %s for writing\r\n", path.c_str());
        return;
    }
    StateFile s{&file, 0};
    const int ret = neo_state_save(state_write, &s);
    printf("NeoPico: %s %s (%lu bytes)\r\n", ret ? "could not save state" : "state saved to",
           path.c_str(), (unsigned long) s.offset);
}

static void load_state(const std::string &path) {
    const Io::File file(path);
    if (!file.isOpen()) return;
    StateFile s{&file, 0};
    const int ret = neo_state_load(state_read, &s);
    printf("NeoPico: %s %s\r\n", ret == 0 ? "state loaded from" : "ignoring state (other game/version):",
           path.c_str());
    if (ret) neo_reset();
}

bool NeoPico::loadRom(const Io::File &file) {
    printf("NeoPico::loadRom: %s\r\n", file.getName().c_str());
    m_romName = file.getName();
    m_sramPath = getSavesPath(Arcade) + "/" + Utility::removeExt(Utility::baseName(m_romName)) + ".srm";
    m_savePath = Utility::replace(m_sramPath, ".srm", ".sav");

    const auto pack = reinterpret_cast<const uint8_t *>(file.getPtr());
    const auto *h = reinterpret_cast<const neo_pack_t *>(pack);
    if (!pack || file.getLength() < sizeof(neo_pack_t) || memcmp(h->magic, "NEOPAK1", 8) != 0) {
        printf("NeoPico::loadRom: not a .neo pack: make one with neopack.py\r\n");
        return false;
    }
    getDisplay()->clear();
    getDisplay()->flip();
    // arcade (MVS) mode, with a BIOS that runs on one (UniBIOS): its battery-backed RAM first, before
    // the PSRAM caches take the rest
#ifdef PICO_BUILD
    // core 1 draws from a snapshot of the frame (~76 KB): allocated first, before the PSRAM areas
    if (neo_set_split(split_wait, split_go)) {
        printf("NeoPico::loadRom: out of memory (frame snapshot): heap %lu KB free, PSRAM largest block %lu KB\r\n",
               (unsigned long) ((Utility::getTotalHeap() - Utility::getUsedHeap()) >> 10),
               (unsigned long) (__psram_largest_free_block() >> 10));
        return false;
    }
#endif
    if (h->flags & NEO_FLAG_MVS_BIOS) backup_alloc();
    // a game too big for the flash comes with game.nev (PSRAM); a small one is all in game.neo
    bool split = false;
    for (const auto &sec: h->sec) split |= (sec.off & NEO_EXT) != 0;
    uint32_t ext_size = 0;
    int err = 0;
    if (split) {
        // game.nev: appended to the pack on the SD card (only the flash part was copied), or beside it
        s_ext_base = h->ext_off;
        const std::string nev = h->ext_off ? getRomsPath(Arcade) + "/" + Utility::baseName(m_romName)
                                           : nev_path(m_romName);
        err = load_nev(h, nev, &ext_size);
        if (err) {
            printf("NeoPico::loadRom: could not load %s (error %d)%s\r\n", nev.c_str(), err,
                   err == -1 ? ": this game needs PSRAM" : err == -5 ? ": out of memory" : "");
            return false;
        }
    }
    static const neo_audio_t audio = {NEO_RATE, on_audio};
    neo_set_audio(&audio);
    err = neo_load(pack, file.getLength(), s_nev, ext_size);
    if (err) {
        printf("NeoPico::loadRom: neo_load failed (error %d)\r\n", err);
        return false;
    }
    s_out_w = s_disp_w >= NEO_W ? NEO_W : s_disp_w;
    s_crop = (NEO_W - s_out_w) / 2;
    neo_set_clip(s_crop, s_out_w);     // only the columns shown are drawn
    // arcade mode (free play: START starts a game, no coins), unless the settings ask for console
    // mode, the BIOS is a console one or there was no room for the backup RAM
    if (getConfig()->getNeoMode() == 0 && s_backup && neo_set_mvs(s_backup, NEO_DIPS_FREE_PLAY) == 0) {
        load_backup(m_sramPath);
        printf("NeoPico: arcade (MVS) mode, free play\r\n");
    } else {
        s_backup = nullptr;
        printf("NeoPico: console (AES) mode\r\n");
    }
    neo_reset();
    printf("NeoPico: %s '%s'\r\n", h->name, h->title);
    if (resumeState()) load_state(m_savePath);
    setStateHandlers(save_state, load_state);     // in-game menu
    if (s_backup) {    // as loaded: nothing to write yet
        s_save_watch.sync(s_backup, 0x10000);
        s_save_writer.sync(s_backup, 0x10000);
    }

    getDisplay()->clear();
#ifdef PICO_BUILD
    // the Z80's fixed program area (32 KB) in RAM: it runs all the time, and from flash/PSRAM its
    // fetches compete with the picture's for the XIP cache. Only with heap to spare (16 KB kept free).
    if (Utility::getTotalHeap() - Utility::getUsedHeap() >= 0x8000 + 0x4000) {
        static uint8_t *z80_fixed;
        if (!z80_fixed) z80_fixed = static_cast<uint8_t *>(malloc(0x8000));
        if (z80_fixed) {
            neo_set_z80_fixed(z80_fixed);
            printf("NeoPico: Z80 program (32 KB) runs from RAM\r\n");
        }
    }
    getDisplay()->flush();
    st7789_idle = lcd_idle;
    s_snd_pending = s_vid_pending = 0;
    pf_init();
    s_core1_run = true;
    multicore_reset_core1();
    multicore_launch_core1(core1_main);
    io_flash_set_core1_pause(core1_flash_pause, core1_flash_resume);
#endif
    return true;
}

bool in_ram(NeoPico::loop)() {
    if (!Core::loop()) {
#ifdef PICO_BUILD
        core1_stop();   // before anything writes to flash (config, saves)
#endif
        return false;
    }

    // retropico A -> A (shoot), B -> B (jump), SELECT -> C (grenade); SELECT + START quits
    const uint16_t buttons = getInput()->getButtons();
    uint32_t pad = 0;
    if (buttons & Input::Button::UP) pad |= NEO_UP;
    if (buttons & Input::Button::DOWN) pad |= NEO_DOWN;
    if (buttons & Input::Button::LEFT) pad |= NEO_LEFT;
    if (buttons & Input::Button::RIGHT) pad |= NEO_RIGHT;
    if (buttons & Input::Button::B1) pad |= NEO_A;
    if (buttons & Input::Button::B2) pad |= NEO_B;
    if (buttons & Input::Button::SELECT) pad |= NEO_C;
    if (buttons & Input::Button::START) pad |= NEO_START;
    neo_set_pad(0, pad);

#ifdef PICO_BUILD
    // pacing: a deadline per frame; auto frameskip: no picture for the next frame when more than
    // half a frame late
    static uint64_t deadline;
    static bool late, render = true;
    const uint32_t frame_us = neo_frame_us();
    if (!deadline) deadline = time_us_64() + frame_us;
    render = !(frameskip() && late && render);
    static uint32_t since_skip = 100;
    since_skip = render ? (since_skip < 100 ? since_skip + 1 : 100) : 0;
    s_skipping = since_skip < 8;
    static uint64_t emu_us;
    const uint64_t e0 = time_us_64();
    neo_run_frame(render, nullptr);
    if (render) frameDrawn();       // pictures drawn by core 1 (fps: frames emulated)
    static uint64_t t_last;     // the previous frame's end
    const uint64_t t = time_us_64();
    emu_us += t - e0;
    static uint64_t wait_us, audio_us, loop_us, last_loop;
    if (last_loop) loop_us += e0 - last_loop;
    last_loop = e0;
    // the backup RAM: in the time left, or late anyway after 8 frames without any
    static uint32_t save_wait;
    if (s_save_writer.active() && (t + 3000 < deadline || ++save_wait > 8)) {
        save_step();
        save_wait = 0;
    }
    if (t < deadline) {
        busy_wait_until(from_us_since_boot(deadline));
        wait_us += deadline - t;
        late = false;
    } else {
        // a whole frame of slack: the audio output paces the loop per buffer (up to ~8 ms at a time),
        // so on-time frames can end up to half a frame late; only skip when really behind
        late = t - deadline > frame_us;
        if (t - deadline > 4 * frame_us) deadline = t;
        // a skipped (cheap) frame still took a whole frame: the audio output paces the loop at real
        // time, the emulation is not behind. Restart from now, or one late moment (a pause, loading)
        // would skip every other frame forever.
        else if (!render && t_last && t - t_last > frame_us * 15 / 16) { deadline = t; late = false; }
    }
    deadline += frame_us;
    t_last = t;
    const uint64_t a0 = time_us_64();
    audio_play(getAudio());
    audio_us += time_us_64() - a0;
    static uint32_t frames;
    if (++frames == 600 && s_nev_file) {
        printf("NeoPico: samples: %lu lines read from the SD card, %lu blocks missed\r\n",
               (unsigned long) s_loaded, (unsigned long) s_misses);
        // last 600 frames (10 s): SD time per frame for sprites (on the emulation's path) and samples
        static uint32_t spr_loads_prev;
        static uint64_t spr_us_prev, adpcm_us_prev;
        printf("NeoPico: per frame: %.2f sprite pages read (%.2f ms), sample reads %.2f ms\r\n",
               (double) (s_spr_loads - spr_loads_prev) / 600.0, (double) (s_spr_read_us - spr_us_prev) / 600000.0,
               (double) (s_adpcm_read_us - adpcm_us_prev) / 600000.0);
        printf("NeoPico: core 0 %.2f ms/frame (emulation, waits for core 1 included), core 1 %.2f ms/picture "
               "(%lu pictures)\r\n", (double) emu_us / 600000.0,
               s_core1_frames ? (double) s_core1_video_us / 1000.0 / s_core1_frames : 0.0,
               (unsigned long) s_core1_frames);
        printf("NeoPico: frame loop %.2f ms: emulation %.2f, pacing wait %.2f, audio out %.2f, other %.2f\r\n",
               (double) loop_us / 600000.0, (double) emu_us / 600000.0, (double) wait_us / 600000.0,
               (double) audio_us / 600000.0, (double) (loop_us - emu_us - wait_us - audio_us) / 600000.0);
        const uint32_t hit = xip_ctrl_hw->ctr_hit, acc = xip_ctrl_hw->ctr_acc;
        printf("NeoPico: core 0 waits for core 1: sound %.2f ms/frame, picture %.2f ms/frame; "
               "flash/PSRAM cache hits %.2f%% (%.1f misses/frame)\r\n",
               (double) s_wait_snd_us / 600000.0, (double) s_wait_vid_us / 600000.0,
               acc ? 100.0 * hit / acc : 0.0, (double) (acc - hit) / 600.0);
        xip_ctrl_hw->ctr_hit = 0;
        xip_ctrl_hw->ctr_acc = 0;
        s_wait_snd_us = s_wait_vid_us = 0;
        loop_us = wait_us = audio_us = 0;
        emu_us = 0;
        s_core1_video_us = s_core1_frames = 0;
        spr_loads_prev = s_spr_loads;
        spr_us_prev = s_spr_read_us;
        adpcm_us_prev = s_adpcm_read_us;
        frames = 0;
    }
#else
    if (s_save_writer.active()) save_step();
    s_audio_frames = 0;
    neo_run_frame(1, on_line);
    if (getOverlay()->isVisible()) getOverlay()->onDraw({});
    getDisplay()->flip();
    frameDrawn();
    if (s_audio_frames) getAudio()->play(s_audio, s_audio_frames);
#endif
    if (s_backup && s_save_watch.poll(s_backup, 0x10000)) s_save_writer.start(m_sramPath);
    return true;
}

void NeoPico::close() {
    printf("NeoPico::close()\r\n");
#ifdef PICO_BUILD
    core1_stop();   // everything handed over is done: the state is complete
    io_flash_set_core1_pause(nullptr, nullptr);
    st7789_idle = nullptr;
#endif
    s_save_writer.stop();
    save_backup(m_sramPath);
    save_state(m_savePath);
}
