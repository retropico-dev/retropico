//
// The bootloader's menu, see menu.h
//

#include "menu.h"
#include "usb_disk.h"
#include "bootloader.h"
#include "retropico_boot.h"
#include "retropico_theme.h"
#ifdef PICO_BUILD
#include <pico/bootrom.h>
#include <hardware/sync.h>
#endif

using namespace p2d;
using namespace retropico;

using Button = Input::Button;

// like the UI: drawn at half size on the RP2040, scaled 2x
#if (defined(PICO_RP2040) && PICO_RP2040) || defined(RETROPICO_UI_HALF)
#define UI_DIV 2
#else
#define UI_DIV 1
#endif

#ifndef PICO_BUILD
bool retropico::canResume() { return true; }
#endif

// ---- screen

Screen::Screen() {
    // one buffer: core 1 is free for the tests, and flash writes have nothing to pause
    const Display::Settings ds{
        .displaySize = {DISPLAY_WIDTH, DISPLAY_HEIGHT},
        .renderSize = {DISPLAY_WIDTH / UI_DIV, DISPLAY_HEIGHT / UI_DIV},
        .renderBounds = {0, 0, DISPLAY_WIDTH, DISPLAY_HEIGHT},
        .bufferingMode = Display::Buffering::Single,
        .format = Display::Format::RGB565
    };
    m_platform = new P2DPlatform(ds);
    m_platform->getInput()->setRepeatDelay(200);
    Theme::init(m_platform->getDisplay());
}

void Screen::begin(const std::string &title, const std::vector<Hint> &hints) {
    auto d = m_platform->getDisplay();
    d->fillRect(0, 0, Theme::W, Theme::H, Night);
    // header, as in the UI
    d->fillRect(0, 0, Theme::W, Theme::headerH, Theme::blend(Night, Panel, 160));
    Theme::gradientLine(0, (int16_t) (Theme::headerH - 2), Theme::W, NeonPink, NeonCyan);
    const int16_t ty = (int16_t) ((Theme::headerH - 2 - Theme::CH) / 2);
    if (Theme::big) {
        Theme::logo((int16_t) (Theme::pad + Theme::textWidth("RETROPICO", 2) / 2),
                    (int16_t) ((Theme::headerH - 2 - 16) / 2), 2);
    } else {
        Theme::text(Theme::pad, ty, "RP", NeonPink);
    }
    Theme::textRight((int16_t) (Theme::W - Theme::pad), ty, title, NeonYellow);
    // footer
    const int16_t y0 = (int16_t) (Theme::H - Theme::footerH);
    d->fillRect(0, y0, Theme::W, Theme::footerH, Theme::blend(Night, Panel, 160));
    d->drawFastHLine(0, y0, Theme::W, Grid);
    int16_t x = Theme::pad;
    for (const auto &h: hints)
        x = Theme::hint(x, (int16_t) (y0 + (Theme::footerH - Theme::CH) / 2 + 1), h.key, h.color, h.text);
}

int16_t Screen::top() { return (int16_t) (Theme::headerH + (Theme::big ? 24 : 6)); }

void Screen::line(int16_t &y, const std::string &text, uint16_t color) {
    // wrapped at the spaces
    const size_t columns = (size_t) ((Theme::W - 2 * Theme::pad) / Theme::CW);
    std::string rest = text;
    do {
        size_t n = rest.size();
        if (n > columns) {
            n = rest.rfind(' ', columns);
            if (n == std::string::npos || n == 0) n = columns;
        }
        Theme::textCentered((int16_t) (Theme::W / 2), y, rest.substr(0, n), color);
        rest = n < rest.size() ? rest.substr(rest[n] == ' ' ? n + 1 : n) : "";
        y = (int16_t) (y + Theme::CH + (Theme::big ? 4 : 2));
    } while (!rest.empty());
    y = (int16_t) (y + (Theme::big ? 6 : 2));
}

uint16_t Screen::keys() {
    auto input = m_platform->getInput();
    input->onUpdate();
    const uint16_t buttons = input->getButtons();
    return buttons == Button::DELAY ? 0 : buttons;
}

void Screen::waitRelease() {
    auto input = m_platform->getInput();
    for (int i = 0; i < 200; i++) {
        input->onUpdate();
        if (!input->getRawButtons()) return;
        m_platform->sleep(10);
    }
}

// ---- menu

Menu::Menu(const TestState *result) : m_screen([] {
    // the stock clock, and no file system (mounting a damaged flash: would format it)
#ifdef PICO_BUILD
    Boot::bootFlags = P2D_BOOT_STOCK_CLOCK | P2D_BOOT_NO_IO;
#endif
    Boot::cpuOverrideMhz = 0;
    return Screen();
}()) {
    if (!canResume()) m_index = UiItem;
    m_screen.waitRelease();
    if (result) showResult(*result);
}

static const char *label(int item, bool big) {
    switch (item) {
        case 0: return "RESUME";
        case 1: return "UI";
        case 2: return "MOUNT SDCARD";
        case 3: return big ? "SDCARD MAX SPEED" : "SDCARD SPEED";
        case 4: return big ? "OVERCLOCK MAX SPEED" : "OVERCLOCK";
        case 5: return big ? "LCD MAX SPEED" : "LCD SPEED";
        case 6: return "BOOTLOADER";
        default: return "FORMAT FLASH";
    }
}

static const char *help(int item) {
    switch (item) {
        case 0: return "Continue the last game";
        case 1: return "Start the game browser";
        case 2: return "Use the SD card from a computer, over USB";
        case 3: return "Find the fastest SD card clock";
        case 4: return "Find the fastest CPU clock";
        case 5: return "Find the fastest LCD clock, by eye";
        case 6: return "USB bootloader, to flash a new uf2";
        default: return "Erase the game and the settings in flash";
    }
}

std::string Menu::value(int item) {
    switch (item) {
        case Resume: return canResume() ? Boot::getGame() : "NO GAME";
        case SdSpeed: return Boot::getSdMaxMhz() ? std::to_string(Boot::getSdMaxMhz()) + " MHZ" : "AUTO";
        case Overclock:
            return Boot::getCpuMhz() ? std::to_string(Boot::getCpuMhz()) + " MHZ"
                                     : "DEFAULT " + std::to_string(Boot::defaultCpuMhz());
        case LcdSpeed:
            return Boot::getLcdMhz() ? std::to_string(Boot::getLcdMhz()) + " MHZ"
                                     : "DEFAULT " + std::to_string(Boot::defaultLcdMhz());
        default: return "";
    }
}

void Menu::draw() {
    m_screen.begin(Theme::big ? "BOOTLOADER" : "BOOT", {{"A", NeonGreen, "SELECT"}});
    auto d = m_screen.platform()->getDisplay();
    const bool big = Theme::big;
    const int16_t rowH = big ? 21 : 11, helpH = big ? 18 : 0;
    const int16_t x0 = big ? 8 : 2, w = (int16_t) (Theme::W - 2 * x0);
    for (int i = 0; i < Count; i++) {
        const bool sel = i == m_index;
        const int16_t y = (int16_t) (Theme::headerH + (big ? 6 : 3) + i * rowH);
        const int16_t ty = (int16_t) (y + (rowH - 1 - Theme::CH) / 2);
        if (sel) {
            d->fillRect(x0, y, w, (int16_t) (rowH - 1), SelectBg);
            d->drawRect(x0, y, w, (int16_t) (rowH - 1), NeonPink);
        } else {
            d->drawFastHLine(x0, (int16_t) (y + rowH - 1), w, RowAlt);
        }
        const std::string l = label(i, big);
        Theme::text((int16_t) (x0 + 5), ty, l, (uint16_t) (sel ? TextLight : TextDim));
        const std::string v = big ? value(i) : "";
        if (v.empty()) continue;
        const uint16_t vc = sel ? (uint16_t) NeonCyan : Theme::blend(NeonCyan, Night, 90);
        const int16_t vx = (int16_t) (x0 + 5 + Theme::textWidth(l) + 12), vw = (int16_t) (x0 + w - 5 - vx);
        if (Theme::textWidth(v) <= vw) Theme::textRight((int16_t) (vx + vw), ty, v, vc);
        else Theme::textClipped(vx, ty, vw, v, vc);
    }
    if (helpH) {
        const int16_t hy = (int16_t) (Theme::H - Theme::footerH - helpH);
        d->drawFastHLine(x0, hy, w, Grid);
        Theme::textCentered((int16_t) (Theme::W / 2), (int16_t) (hy + (helpH - Theme::CH) / 2), help(m_index), NeonYellow);
    }
    m_screen.end();
}

void Menu::run() {
    bool redraw = true;
    while (!m_quit) {
        if (redraw) draw();
        const uint16_t keys = m_screen.keys();
        redraw = keys != 0;
        if (keys & Button::QUIT) break;
        if (keys & Button::UP) m_index = m_index > 0 ? m_index - 1 : Count - 1;
        else if (keys & Button::DOWN) m_index = m_index < Count - 1 ? m_index + 1 : 0;
        else if (keys & (Button::B1 | Button::START)) {
            m_screen.waitRelease();
            select();
        }
        m_screen.platform()->sleep(10);
    }
}

void Menu::select() {
    switch (m_index) {
        case Resume:
            if (canResume()) reboot(FLASH_MAGIC_CORE);
            else page("RESUME", {{"No game to resume", NeonRed}}, {{"B", NeonPink, "BACK"}}, Button::B2 | Button::B1);
            break;
        case UiItem: reboot(FLASH_MAGIC_UI);
            break;
        case MountSd: mountSd();
            break;
        case SdSpeed: testPage(TestKind::SdCard);
            break;
        case Overclock: testPage(TestKind::CpuStep);
            break;
        case LcdSpeed: testPage(TestKind::Lcd);
            break;
        case Bootsel:
            page("BOOTLOADER", {
                     {"USB bootloader", TextLight},
                     {"Copy retropico.uf2 to the drive on the computer", TextDim}
                 }, {}, 0);
#ifdef PICO_BUILD
            reset_usb_boot(0, 0);
            while (true) tight_loop_contents();
#endif
            break;
        case FormatFlash: formatFlash();
            break;
        default: break;
    }
}

void Menu::reboot(uint32_t magic) {
    m_screen.platform()->reboot(magic);
    m_quit = true;      // Linux
}

uint16_t Menu::page(const std::string &title, const std::vector<std::pair<std::string, uint16_t>> &lines,
                    const std::vector<Screen::Hint> &hints, uint16_t keys) {
    m_screen.begin(title, hints);
    int16_t y = Screen::top();
    for (const auto &l: lines) Screen::line(y, l.first, l.second);
    m_screen.end();
    while (keys) {
        const uint16_t k = m_screen.keys() & (keys | Button::QUIT);
        if (k) {
            m_screen.waitRelease();
            return k;
        }
        m_screen.platform()->sleep(10);
    }
    return 0;
}

void Menu::testPage(TestKind kind) {
    const bool sd = kind == TestKind::SdCard;
    const bool lcd = kind == TestKind::Lcd;
    const std::string title = sd ? "SD SPEED" : lcd ? "LCD SPEED" : "OVERCLOCK";
    const std::vector<std::pair<std::string, uint16_t>> lines = lcd
        ? std::vector<std::pair<std::string, uint16_t>>{
            {"Now: " + value(LcdSpeed), NeonCyan},
            {"Shows a picture faster and faster. A: it is perfect. B: wrong pixels, lines or colors", TextLight},
            {"Black or unreadable screen: press B, or wait 20 seconds", NeonYellow}}
        : sd
        ? std::vector<std::pair<std::string, uint16_t>>{
            {"Now: " + value(SdSpeed), NeonCyan},
            {"Reads the card faster and faster, up to the first error", TextLight},
            {"The card is only read. Run it again after changing the CPU clock", TextDim}}
        : std::vector<std::pair<std::string, uint16_t>>{
            {"Now: " + value(Overclock), NeonCyan},
            {"Tests the CPU and the memories faster and faster, then the best clock for a minute", TextLight},
            {"The screen may freeze or go black for some seconds. If a game crashes later: SELECT here", TextDim}};
    const uint16_t k = page(title, lines, {
                                {"A", NeonGreen, "TEST"}, {Theme::big ? "SELECT" : "SE", NeonYellow, Theme::big ? "USE DEFAULT" : "DEF"},
                                {"B", NeonPink, Theme::big ? "BACK" : ""}
                            }, Button::B1 | Button::B2 | Button::SELECT);
    if (k & Button::SELECT) {
        if (sd) Boot::setSdMaxMhz(0);
        else if (lcd) Boot::setLcdMhz(0);
        else Boot::setCpuMhz(0);
    } else if (k & Button::B1) {
        Tests::start(kind);
    }
}

void Menu::showResult(TestState s) {
    const bool sd = s.kind == TestKind::SdCard;
    if (s.kind == TestKind::None || s.result == TestResult::Cancelled) return;
    const bool lcd = s.kind == TestKind::Lcd;
    m_index = sd ? SdSpeed : lcd ? LcdSpeed : Overclock;
    std::vector<std::pair<std::string, uint16_t>> lines;
    if (s.result == TestResult::Ok) {
        if (sd) Boot::setSdMaxMhz((uint8_t) s.good);
        else if (lcd) Boot::setLcdMhz((uint8_t) s.good);
        else Boot::setCpuMhz(s.good);
        lines = {{std::to_string(s.good) + " MHz", NeonGreen}, {lcd ? "The fastest clock you found perfect" : "No error at this clock", TextLight},
                 {"Saved: used by the games and the UI", TextDim}};
        if (!sd && !lcd) lines.push_back({"Now run the LCD and SD card tests: their clocks come from this one", NeonYellow});
    } else if (s.result == TestResult::NoCard) {
        lines = {{"No SD card found", NeonRed}, {"Nothing was changed", TextDim}};
    } else {
        lines = {{"The test failed at the lowest clock", NeonRed},
                 {sd ? "Check the card and its wiring" : lcd ? "Check the wiring of the LCD" : "Nothing was changed", TextLight}};
    }
    page(sd ? "SD SPEED" : lcd ? "LCD SPEED" : "OVERCLOCK", lines, {{"A", NeonGreen, "OK"}}, Button::B1 | Button::B2 | Button::START);
}

void Menu::mountSd() {
    page("USB DRIVE", {{"Starting...", TextLight}}, {}, 0);
    if (!UsbDisk::start()) {
        page("USB DRIVE", {{"No SD card found", NeonRed}}, {{"B", NeonPink, "BACK"}}, Button::B1 | Button::B2);
        return;
    }
    // drawing takes time from the transfers: only what changes, twice a second
    Clock clock;
    std::string shown;
    while (true) {
        UsbDisk::task();
        if (shown.empty() || clock.getElapsedTime().asMilliseconds() >= 500) {
            const std::string state = UsbDisk::ejected() ? "Ejected: you can leave"
                                      : UsbDisk::connected() ? "Connected" : "Plug the USB cable in a computer";
            const std::string count = "Read " + std::to_string(UsbDisk::readKb() / 1024) + " MB, written "
                                      + std::to_string(UsbDisk::writtenKb() / 1024) + " MB";
            const std::string now = state + count + (UsbDisk::failed() ? "!" : "");
            if (now != shown) {
                std::vector<std::pair<std::string, uint16_t>> lines = {
                    {state, UsbDisk::connected() || UsbDisk::ejected() ? NeonGreen : NeonYellow}, {count, TextLight}
                };
                if (UsbDisk::failed()) lines.push_back({"SD card error: check the last files copied", NeonRed});
                if (!UsbDisk::ejected()) lines.push_back({"Eject the drive on the computer before leaving", TextDim});
                page("USB DRIVE", lines, {{"B", NeonPink, "LEAVE"}}, 0);
                shown = now;
            }
            clock.restart();
        }
        if (m_screen.keys() & (Button::B2 | Button::QUIT)) break;
    }
    UsbDisk::stop();
    // back through a reboot: the USB controller and the card start clean
    m_screen.waitRelease();
#ifdef PICO_BUILD
    reboot(FLASH_MAGIC_MENU);
#endif
}

void Menu::formatFlash() {
    const uint16_t k = page("FORMAT FLASH", {
                                {"Erase the flash file system?", NeonYellow},
                                {"The game copied there and the UI settings are lost. The SD card is not touched", TextLight}
                            }, {{Theme::big ? "START" : "ST", NeonRed, "FORMAT"}, {"B", NeonPink, "BACK"}},
                            Button::START | Button::B2);
    if (!(k & Button::START)) return;
    page("FORMAT FLASH", {{"Formatting...", TextLight}}, {}, 0);
#ifdef PICO_BUILD
    const bool ok = Io::format(Io::Device::Flash);
#else
    const bool ok = true;
#endif
    Boot::setCore("", "");      // its game is gone
    page("FORMAT FLASH", {{ok ? "Done" : "The format failed", ok ? NeonGreen : NeonRed}}, {{"A", NeonGreen, "OK"}},
         Button::B1 | Button::B2 | Button::START);
}
