//
// The bootloader's speed tests, see tests.h
//

#include "tests.h"
#include "menu.h"
#include "bootloader.h"
#include "retropico_boot.h"
#include "retropico_theme.h"

#ifdef PICO_BUILD
#include <cmath>
#include <pico/multicore.h>
#include <pico/time.h>
#include <hardware/watchdog.h>
#include <hardware/flash.h>
#include "sdcard.h"
#endif

using namespace p2d;
using namespace retropico;

#if defined(PICO_RP2040) && PICO_RP2040
// the flash runs at half the CPU clock
const uint16_t Tests::cpuClocks[] = {200, 240, 252, 264, 276, 280, 288, 300, 0};
#else
// up to 396 MHz the flash runs at a third of the CPU clock (132 MHz at most); above it would need a
// quarter, which makes games slower, not faster
const uint16_t Tests::cpuClocks[] = {252, 300, 324, 336, 360, 372, 384, 396, 0};
#endif

TestState Tests::nextCpu(TestState s, bool ok) {
    int i = 0;
    while (cpuClocks[i] && cpuClocks[i] != s.mhz) i++;
    s.started = false;
    if (ok) {
        s.good = s.mhz;
        if (s.kind == TestKind::CpuSoak) {
            s.result = TestResult::Ok;
        } else if (cpuClocks[i] && cpuClocks[i + 1]) {
            s.mhz = cpuClocks[i + 1];
        } else {
            s.kind = TestKind::CpuSoak;     // the last clock works: test it longer
        }
        return s;
    }
    // the clock before this one: test it longer (a soak that fails goes down one more)
    if (s.kind == TestKind::CpuSoak) s.good = i > 0 ? cpuClocks[i - 1] : 0;
    s.kind = TestKind::CpuSoak;
    if (s.good) s.mhz = s.good;
    else s.result = TestResult::Failed;
    return s;
}

// ---- LCD: nothing can be read back from it, the user looks at a test picture

#define LCD_ANSWER_MS 20000

static uint16_t lcdCap(uint32_t cpuMhz, uint32_t cycles) { return (uint16_t) ((cpuMhz + cycles - 1) / cycles); }

uint16_t Tests::firstLcd(uint32_t cpuMhz) {
    const uint32_t cycles = cpuMhz / 50;
    return lcdCap(cpuMhz, cycles < 2 ? 2 : cycles);
}

TestState Tests::nextLcd(TestState s, bool ok, uint32_t cpuMhz) {
    s.started = false;
    if (!ok) {
        s.result = s.good ? TestResult::Ok : TestResult::Failed;
        return s;
    }
    s.good = s.mhz;
    const uint32_t cycles = (cpuMhz + s.mhz - 1) / s.mhz;     // per bit, as in the LCD driver
    if (cycles <= 2 || cpuMhz > 125 * (cycles - 1)) s.result = TestResult::Ok;
    else s.mhz = lcdCap(cpuMhz, cycles - 1);
    return s;
}

// the splash scene, moving, with what is hardest to send: a data line that changes at every bit, pixels
// that are all different from the next one, and a smooth ramp where a wrong bit shows
static void drawLcdTest(Screen &screen, const TestState &s, uint32_t ms) {
    auto d = screen.platform()->getDisplay();
    const int16_t W = Theme::W, H = Theme::H;
    const bool big = Theme::big;
    Theme::scene(ms);
    Theme::logo((int16_t) (W / 2), (int16_t) (H * 5 / 100), big ? 4 : 2);
    const int16_t bh = (int16_t) (H * 6 / 100), y0 = (int16_t) (H * 24 / 100);
    const int shift = (int) (ms / 100);
    for (int16_t y = 0; y < bh; y++) {
        for (int16_t x = 0; x < W; x++) {
            const int v = x * 32 / W;
            d->put(x, (int16_t) (y0 + y), (x * 8 / W + shift / 8) & 1 ? 0xaaaa : 0x5555);
            d->put(x, (int16_t) (y0 + bh + y), (x + y + shift) & 1 ? 0xffff : 0x0000);
            d->put(x, (int16_t) (y0 + 2 * bh + y), (uint16_t) (v << 11 | v << 6 | v));
        }
    }
    const int16_t ph = (int16_t) (H * 30 / 100), py = (int16_t) (H - ph);
    d->fillRect(0, py, W, ph, Night);
    Theme::gradientLine(0, py, W, NeonPink, NeonCyan);
    int16_t y = (int16_t) (py + (big ? 10 : 4));
    const int left = ms < LCD_ANSWER_MS ? (int) (LCD_ANSWER_MS - ms + 999) / 1000 : 0;
    Screen::line(y, "LCD " + std::to_string(s.mhz) + " MHz (" + std::to_string(left) + ")", NeonYellow);
    if (big) Screen::line(y, "Is the picture perfect?", TextLight);
    const int16_t hy = (int16_t) (H - Theme::CH - (big ? 8 : 3));
    const int16_t x = Theme::hint(Theme::pad, hy, "A", NeonGreen, big ? "PERFECT, GO FASTER" : "GOOD");
    Theme::hint(x, hy, "B", NeonPink, big ? "GLITCHES" : "BAD");
    screen.end();
}

// ---- the progress screen

static void drawProgress(Screen &screen, const TestState &s, const std::string &what, int pct) {
    const bool sd = s.kind == TestKind::SdCard;
    screen.begin(sd ? "SD SPEED" : "OVERCLOCK", {{"B", NeonPink, "CANCEL"}});
    int16_t y = Screen::top();
    Screen::line(y, sd ? "Testing the SD card" : s.kind == TestKind::CpuSoak ? "Final check" : "Testing the CPU clock",
                 TextLight);
    Screen::line(y, std::to_string(s.mhz) + " MHz", NeonYellow);
    y = (int16_t) (y + 4);
    const int16_t w = (int16_t) (Theme::W * 80 / 100);
    Theme::progress((int16_t) ((Theme::W - w) / 2), y, w, (int16_t) (Theme::big ? 16 : 10), pct);
    y = (int16_t) (y + (Theme::big ? 28 : 14));
    Screen::line(y, what, TextDim);
    if (s.good) Screen::line(y, "Works so far: " + std::to_string(s.good) + " MHz", NeonGreen);
    if (!sd && Theme::big) {
        y = (int16_t) (y + 6);
        Screen::line(y, "A freeze is normal: it restarts by itself after 8 seconds", TextDim);
    }
    screen.end();
}

#ifdef PICO_BUILD

#define WATCHDOG_MS 8000            // about the most the RP2040 can do
#define CPU_STEP_MS 5000
#define CPU_SOAK_MS 60000
#define FLASH_TEST_WORDS (1024 * 1024 / 4)   // the bootloader and the first banks

[[noreturn]] static void rebootWith(TestState s) {
    s.started = false;
    watchdog_hw->scratch[1] = s.pack();
    watchdog_hw->scratch[0] = FLASH_MAGIC_TEST;
    watchdog_reboot(0, 0, 10);
    while (true) tight_loop_contents();
}

// read from the chip, not from the cache
static uint32_t flashHash() {
    const auto *p = reinterpret_cast<const uint32_t *>(XIP_NOCACHE_NOALLOC_BASE);
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < FLASH_TEST_WORDS; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

// every word depends on its address and on the seed: a wrong address shows too
static bool memoryTest(volatile uint32_t *mem, uint32_t words, uint32_t seed) {
    for (uint32_t i = 0; i < words; i++) mem[i] = (i * 2654435761u) ^ seed;
    for (uint32_t i = 0; i < words; i++) if (mem[i] != ((i * 2654435761u) ^ seed)) return false;
    // random order (no burst, more cache misses)
    uint32_t r = seed | 1;
    for (uint32_t n = 0; n < words / 8; n++) {
        r ^= r << 13;
        r ^= r >> 17;
        r ^= r << 5;
        const uint32_t i = r % words;
        if (mem[i] != ((i * 2654435761u) ^ seed)) return false;
    }
    return true;
}

// identities that only hold when every operation is right
static bool cpuTest(uint32_t seed) {
    uint32_t r = seed | 1;
    for (int n = 0; n < 20000; n++) {
        r ^= r << 13;
        r ^= r >> 17;
        r ^= r << 5;
        const volatile uint32_t a = r, b = (r >> 7 & 0xffff) + 1;
        const uint32_t q = a / b, m = a % b;
        if (q * b + m != a) return false;
        const uint64_t s = (uint64_t) a + b;
        const uint64_t aa = (uint64_t) a * a, ab = (uint64_t) a * b, bb = (uint64_t) b * b;
        if (s * s != aa + 2 * ab + bb) return false;
        // exact in single precision (24 bits)
        const volatile float x = (float) (a & 0xfff), y = (float) (b & 0xfff);
        const volatile float p = x * y, z = p + x;
        if ((uint32_t) p != (a & 0xfff) * (b & 0xfff) || (uint32_t) z != (a & 0xfff) * ((b & 0xfff) + 1)) return false;
    }
    return true;
}

static volatile uint32_t s_core1_count;
static volatile bool s_core1_failed;
static uint32_t s_flash_hash;
static uint32_t s_core1_mem[4096];

static void core1Main() {
    for (uint32_t seed = 0x12345678;; seed = seed * 1103515245u + 12345u) {
        if (!cpuTest(seed) || !memoryTest(s_core1_mem, 4096, seed) || flashHash() != s_flash_hash) s_core1_failed = true;
        s_core1_count = s_core1_count + 1;
    }
}

// both cores on the CPU, the SRAM, the flash and the PSRAM, with the LCD running
static bool cpuStep(Screen &screen, const TestState &s, bool &cancelled) {
    if (Boot::currentCpuMhz() != s.mhz) {
        printf("Tests: the clock is %lu MHz, not %i\r\n", (unsigned long) Boot::currentCpuMhz(), s.mhz);
        return false;
    }
    s_flash_hash = watchdog_hw->scratch[2];

    // as much SRAM as there is, but some for the drawing code
    uint32_t *sram = nullptr, *psram = nullptr;
    uint32_t sramBytes = 384 * 1024, psramBytes = 0;
#ifdef GPIO_PIN_PSRAM_CS
    for (void *spare = smalloc(24 * 1024); spare; spare = nullptr) {
        while (sramBytes && !(sram = (uint32_t *) smalloc(sramBytes))) sramBytes -= 16 * 1024;
        free(spare);
    }
    for (psramBytes = 8 * 1024 * 1024; psramBytes && !(psram = (uint32_t *) pmalloc(psramBytes));) psramBytes -= 256 * 1024;
#else
    for (void *spare = malloc(24 * 1024); spare; spare = nullptr) {
        while (sramBytes && !(sram = (uint32_t *) malloc(sramBytes))) sramBytes -= 16 * 1024;
        free(spare);
    }
#endif
    if (!sram) sramBytes = 0;
    printf("Tests: %i MHz: testing %lu KB of SRAM, %lu KB of PSRAM\r\n", s.mhz, sramBytes / 1024, psramBytes / 1024);

    multicore_launch_core1(core1Main);
    const uint32_t total = s.kind == TestKind::CpuSoak ? CPU_SOAK_MS : CPU_STEP_MS;
    const uint32_t start = to_ms_since_boot(get_absolute_time());
    const std::string what = psram ? "CPU, RAM, flash, PSRAM" : "CPU, RAM, flash";
    constexpr uint32_t window = 1024 * 1024;        // of PSRAM per loop
    uint32_t now = start, core1Seen = 0, core1Time = start, drawn = 0;
    for (uint32_t loop = 0; now - start < total; loop++) {
        const uint32_t seed = (loop + 1) * 0x9e3779b9u;
        if (!cpuTest(seed)) {
            printf("Tests: core 0: wrong result\r\n");
            return false;
        }
        if (sram && !memoryTest(sram, sramBytes / 4, seed)) {
            printf("Tests: SRAM error\r\n");
            return false;
        }
        if (psram) {
            const uint32_t windows = psramBytes / window;
            const uint32_t offset = windows ? (loop % windows) * window : 0;
            if (!memoryTest(psram + offset / 4, (windows ? window : psramBytes) / 4, seed)) {
                printf("Tests: PSRAM error\r\n");
                return false;
            }
        }
        now = to_ms_since_boot(get_absolute_time());
        if (s_core1_count != core1Seen) {
            core1Seen = s_core1_count;
            core1Time = now;
        }
        if (s_core1_failed || now - core1Time > 4000) {
            printf("Tests: core 1: %s\r\n", s_core1_failed ? "wrong result" : "stopped");
            return false;
        }
        if (screen.keys() & Input::Button::B2) {
            cancelled = true;
            return false;
        }
        if (now - drawn > 250) {
            drawProgress(screen, s, what, (int) ((now - start) * 100 / total));
            drawn = now;
        }
        watchdog_update();
    }
    return true;
}

// ---- SD card

enum class SdCheck { Ok, Errors, NoCard, NotFaster, Cancelled };

// reads the card at this clock cap, the way the games set it up
static SdCheck sdCheck(Screen &screen, const TestState &s, float mhz, uint32_t sectors, int passes, uint32_t *reference) {
    static uint8_t buf[8192];
    constexpr uint32_t first = 8192;                // 4 MB into the card
    drawProgress(screen, s, "Reading", 0);
    io_sdcard_set_max_mhz((float) s.mhz);
    if (!io_sdcard_init()) return SdCheck::NoCard;
    const float clock = io_sdcard_get_clock();
    if (clock < mhz - 0.5f) return SdCheck::NotFaster;  // no high speed mode: 25 MHz at most
    const uint32_t errors = io_sdcard_crc_errors();
    uint32_t drawn = 0;
    for (int pass = 0; pass < passes; pass++) {
        uint32_t h = 2166136261u;
        for (uint32_t sec = 0; sec < sectors; sec += sizeof(buf) / 512) {
            if (io_sdcard_read(first + sec, 0, buf, sizeof(buf)) != (int32_t) sizeof(buf)
                || io_sdcard_crc_errors() != errors) {
                printf("Tests: SD card @ %.1f MHz: errors\r\n", (double) clock);
                return SdCheck::Errors;
            }
            for (uint32_t i = 0; i < sizeof(buf); i += 4) h = (h ^ *(uint32_t *) (buf + i)) * 16777619u;
            if (screen.keys() & Input::Button::B2) return SdCheck::Cancelled;
            const uint32_t now = to_ms_since_boot(get_absolute_time());
            if (now - drawn > 250) {
                drawProgress(screen, s, "Reading", (int) ((pass * sectors + sec) * 100 / (sectors * passes)));
                drawn = now;
            }
            watchdog_update();
        }
        if (reference) {
            if (!*reference) *reference = h;        // the slowest clock, first pass
            if (h != *reference) {
                printf("Tests: SD card @ %.1f MHz: different data\r\n", (double) clock);
                return SdCheck::Errors;
            }
        }
    }
    printf("Tests: SD card @ %.1f MHz: ok\r\n", (double) clock);
    return SdCheck::Ok;
}

// slowest clock first, up to the first one with errors; then a longer read at the best one
static TestState sdTest(Screen &screen, TestState s) {
    // the clocks the driver can make: CPU clock / 3 / divider, 12 to 50 MHz
    const auto cpu = (float) Boot::currentCpuMhz();
    const auto cap = [cpu](int div) { return (uint16_t) std::ceil(cpu / 3.0f / (float) div - 0.05f); };
    const int slowest = std::max(2, (int) (cpu / 36.0f));
    int div = slowest, best = 0;
    uint32_t reference = 0;
    for (; div >= 2 && cpu / 3.0f / (float) div < 50.5f; div--) {
        s.mhz = cap(div);
        watchdog_hw->scratch[1] = s.pack();         // a crash keeps the best clock so far
        const auto r = sdCheck(screen, s, cpu / 3.0f / (float) div, 4096, 2, &reference);
        if (r == SdCheck::NoCard && !best) s.result = TestResult::NoCard;
        if (r == SdCheck::Cancelled) s.result = TestResult::Cancelled;
        if (s.result != TestResult::Running) return s;
        if (r != SdCheck::Ok) break;
        best = div;
        s.good = s.mhz;
    }
    for (; best && best <= slowest; best++) {
        s.mhz = s.good = cap(best);
        const auto r = sdCheck(screen, s, cpu / 3.0f / (float) best, 16384, 1, nullptr);
        if (r == SdCheck::Cancelled) {
            s.result = TestResult::Cancelled;
            return s;
        }
        if (r == SdCheck::Ok) {
            s.result = TestResult::Ok;
            return s;
        }
    }
    s.good = 0;
    s.result = TestResult::Failed;
    return s;
}

// A: perfect. B, or no answer (nothing to read on the screen): not
static bool lcdStep(Screen &screen, const TestState &s) {
    screen.waitRelease();
    const uint32_t start = to_ms_since_boot(get_absolute_time());
    while (true) {
        const uint32_t ms = to_ms_since_boot(get_absolute_time()) - start;
        if (ms > LCD_ANSWER_MS) return false;
        drawLcdTest(screen, s, ms);
        // not too soon: a key held since the last answer repeats on a serial console
        const uint16_t keys = screen.keys();
        if (ms > 1000 && keys & (Input::Button::B1 | Input::Button::B2)) return keys & Input::Button::B1;
        watchdog_update();
    }
}

// ---- steps

TestState Tests::start(TestKind kind) {
    TestState s;
    s.kind = kind;
    if (kind == TestKind::CpuStep) {
        s.mhz = cpuClocks[0];
        watchdog_hw->scratch[2] = flashHash();      // at the stock clock
    } else if (kind == TestKind::Lcd) {
        // at the CPU clock of the games
        s.mhz = firstLcd(Boot::getCpuMhz() ? Boot::getCpuMhz() : Boot::defaultCpuMhz());
    }
    rebootWith(s);
}

TestState Tests::run() {
    TestState s = TestState::unpack(watchdog_hw->scratch[1]);
    printf("Tests: kind %i, result %i, %i MHz, best %i%s\r\n", (int) s.kind, (int) s.result, s.mhz, s.good,
           s.started ? ", crashed" : "");
    if (s.result == TestResult::Running && s.started) {
        if (s.kind == TestKind::SdCard) {
            s.result = s.good ? TestResult::Ok : TestResult::Failed;
        } else if (s.kind == TestKind::Lcd) {
            s = nextLcd(s, false, 0);       // reset by the user: nothing to see
        } else {
            s = nextCpu(s, false);
        }
    }
    if (s.result != TestResult::Running || s.kind == TestKind::None) return s;

    // leave the stock clock
    s.started = true;
    watchdog_hw->scratch[1] = s.pack();
    watchdog_enable(WATCHDOG_MS, false);
    Boot::bootFlags = P2D_BOOT_NO_IO;
    Boot::cpuOverrideMhz = s.kind == TestKind::CpuStep || s.kind == TestKind::CpuSoak ? s.mhz : 0;
    Boot::lcdOverrideMhz = s.kind == TestKind::Lcd ? s.mhz : 0;
    Screen screen;
    if (s.kind == TestKind::SdCard) {
        s = sdTest(screen, s);
    } else if (s.kind == TestKind::Lcd) {
        s = nextLcd(s, lcdStep(screen, s), Boot::currentCpuMhz());
    } else {
        bool cancelled = false;
        drawProgress(screen, s, "Starting", 0);
        const bool ok = cpuStep(screen, s, cancelled);
        if (cancelled) s.result = TestResult::Cancelled;
        else s = nextCpu(s, ok);
    }
    rebootWith(s);
}

TestState Tests::previewState() { return {}; }

#else

// Linux: simulated
#include <cstdlib>
#include <unistd.h>

static Screen *s_screen;

TestState Tests::start(TestKind) { return {}; }

TestState Tests::run() { return {}; }

// BL_RESULT=sd|cpu|cpufail|nocard|lcdok|progress|lcd: a result (or the progress or LCD test screen) to look at
TestState Tests::previewState() {
    TestState s;
    const std::string r = getenv("BL_RESULT") ? getenv("BL_RESULT") : "";
    if (r == "progress") {
        s.kind = TestKind::CpuStep;
        s.mhz = 372;
        s.good = 360;
        s_screen = new Screen();
        for (int i = 0; i < 100; i++) {
            drawProgress(*s_screen, s, "CPU, RAM, flash, PSRAM", i);
            s_screen->keys();
            usleep(30000);
        }
        exit(0);
    }
    if (r == "lcd") {
        s.kind = TestKind::Lcd;
        s.mhz = 93;
        s_screen = new Screen();
        for (uint32_t ms = 0; ms < 3000; ms += 30) {
            drawLcdTest(*s_screen, s, ms);
            s_screen->keys();
            usleep(30000);
        }
        exit(0);
    }
    if (r.empty()) return s;
    s.kind = r == "sd" || r == "nocard" ? TestKind::SdCard : TestKind::CpuSoak;
    s.result = r == "nocard" ? TestResult::NoCard : r == "cpufail" ? TestResult::Failed : TestResult::Ok;
    if (r == "lcdok") s.kind = TestKind::Lcd;
    s.good = s.mhz = r == "sd" ? 40 : r == "lcdok" ? 75 : 360;
    return s;
}

#endif
