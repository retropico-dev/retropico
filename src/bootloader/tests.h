//
// The bootloader's speed tests: the fastest SD card, CPU and LCD clocks that work on this board.
//
// They run in the conditions of the games: every CPU clock tried is a reboot into the bootloader, which
// then starts libpico2d at that clock (its voltage, flash, PSRAM and LCD timings are the games' ones). The
// watchdog is on: a crash is a reboot too. The state of the test is in the watchdog scratch registers,
// which a reboot keeps. Nothing is saved before the end, when the bootloader is back at the stock clock;
// a power cycle in the middle cancels the test.
//

#ifndef BOOTLOADER_TESTS_H
#define BOOTLOADER_TESTS_H

#include <cstdint>

namespace retropico {
    enum class TestKind : uint8_t { None, SdCard, CpuStep, CpuSoak, Lcd };

    enum class TestResult : uint8_t { Running, Ok, Failed, Cancelled, NoCard };

    struct TestState {
        TestKind kind = TestKind::None;
        TestResult result = TestResult::Running;
        bool started = false;   // the current step started: found set at power-on, it crashed
        uint16_t mhz = 0;       // clock tried
        uint16_t good = 0;      // best clock that worked so far (0: none)

        uint32_t pack() const {
            return (uint32_t) kind | (uint32_t) result << 4 | (uint32_t) started << 8
                   | (uint32_t) mhz << 12 | (uint32_t) good << 22;
        }

        static TestState unpack(uint32_t v) {
            TestState s;
            s.kind = (TestKind) (v & 15);
            s.result = (TestResult) (v >> 4 & 15);
            s.started = v >> 8 & 1;
            s.mhz = v >> 12 & 1023;
            s.good = v >> 22 & 1023;
            return s;
        }
    };

    class Tests {
    public:
        // CPU clocks tried, slowest first (0 at the end). Exact from the 12 MHz crystal
        static const uint16_t cpuClocks[];

        // the state after a CPU step or soak that worked or not: the next step, or a result
        static TestState nextCpu(TestState s, bool ok);

        // LCD clocks tried: the CPU clock divided by a whole number, 50 to 125 MHz. first: the slowest one
        // (MHz, rounded up: a cap for the driver). next: the state after the user's answer
        static uint16_t firstLcd(uint32_t cpuMhz);

        static TestState nextLcd(TestState s, bool ok, uint32_t cpuMhz);

        // reboot to start a test (Linux: returns its simulated result)
        static TestState start(TestKind kind);

        // at power-on, in a test: runs the current step and reboots to the next one, or returns the
        // result when the test is over
        static TestState run();

        // Linux: a result to show first ($BL_RESULT)
        static TestState previewState();
    };
}

#endif //BOOTLOADER_TESTS_H
