//
// Created by cpasjuste on 14/06/23.
//

#include "main.h"
#include "filer.h"
#include "retropico_colors.h"
#include "../bootloader/bootloader.h"
#include "zip.h"
#include <strings.h>

#include <functional>


// Arcade games: their core is sd:/cores/<ext>.bin (the game file's extension, lowercase), a standalone
// firmware linked for the arcade bank (src/bootloader/memmap_arcade.ld). Writes it to the bank, only the
// sectors that differ (relaunching a game of the same core writes nothing). Returns an error message,
// empty when the bank holds the core.
static std::string installArcadeCore(const std::string &rom, const std::function<void(uint8_t)> &onProgress) {
    const auto dot = rom.rfind('.');
    if (dot == std::string::npos) return "unknown game type";
    std::string ext = rom.substr(dot + 1);
    for (auto &c: ext) c = (char) tolower((unsigned char) c);
#ifdef LINUX
    // Linux: the cores are separate programs
    (void) onProgress;
    return "";
#elif !defined(PICO_USE_BOOTLOADER)
    // a UI built without the bootloader (debugging with a probe): no arcade bank to write a core to
    (void) onProgress;
    return "arcade games need a PICO_USE_BOOTLOADER build";
#else
    const std::string corePath = "sd:/cores/" + ext + ".bin";
    const p2d::Io::File file(corePath);
    if (!file.isOpen()) return "core " + ext + ".bin not found in sd:/cores";
    const auto bank = (uint32_t) &__ARCADE_START;
    const uint32_t bankSize = (uint32_t) &__FLASHLOADER_END - bank;
    const uint32_t size = file.getLength();
    if (size < 0x200 || size > bankSize) return "core " + ext + ".bin: bad size";

    // a whole flash sector: static (4 KB would overflow the core 0 stack)
    static uint8_t buf[FLASH_SECTOR_SIZE];
    // the vector table at the start (RP2350 image, as the bootloader checks it): initial stack in SRAM,
    // reset handler inside the bank. A wrong file must not end up in the bank.
    memset(buf, 0xff, sizeof(buf));
    if (file.read(0, size < FLASH_SECTOR_SIZE ? size : FLASH_SECTOR_SIZE, (char *) buf) <= 0)
        return "core " + ext + ".bin: read error";
    uint32_t sp, reset;
    memcpy(&sp, buf, 4);
    memcpy(&reset, buf + 4, 4);
    if (sp < 0x20000000u || sp > 0x20082000u || reset <= XIP_BASE + bank || reset >= XIP_BASE + bank + bankSize) {
        return "core " + ext + ".bin: not a core for this device";
    }

    // the first sector (the one the bootloader validates) is erased before anything else changes and
    // written last: an interrupted update leaves an invalid bank (the bootloader starts the UI), never
    // a valid header on a half written core
    const auto *flash = (const uint8_t *) (XIP_BASE + bank);
    int written = 0;
    bool headerErased = false;
    for (uint32_t i = 1; i <= (size + FLASH_SECTOR_SIZE - 1) / FLASH_SECTOR_SIZE; i++) {
        const uint32_t off = i * FLASH_SECTOR_SIZE < size ? i * FLASH_SECTOR_SIZE : 0;     // sector 0 last
        const uint32_t n = size - off < FLASH_SECTOR_SIZE ? size - off : FLASH_SECTOR_SIZE;
        memset(buf, 0xff, sizeof(buf));
        if (file.read(off, n, (char *) buf) != (int32_t) n) return "core " + ext + ".bin: read error";
        if (memcmp(buf, flash + off, FLASH_SECTOR_SIZE) != 0) {
            if (off && !headerErased) {
                p2d::io_flash_erase_sector(bank);
                headerErased = true;
            }
            p2d::io_flash_write_sector(bank + off, buf);
            written++;
        }
        onProgress((uint8_t) ((uint64_t) i * 100 / ((size + FLASH_SECTOR_SIZE - 1) / FLASH_SECTOR_SIZE)));
    }
    printf("Filer: arcade core %s: %i KB written (%lu KB)\r\n", corePath.c_str(), written * 4,
           (unsigned long) (size >> 10));
    return "";
#endif
}

using namespace p2d;
using namespace retropico;

Filer::Filer(const Utility::Vec2i &pos, const Utility::Vec2i &size) : Widget(pos, size) {
    p_platform = Ui::getInstance()->getPlatform();

    m_line_height = UI_FONT_HEIGHT + 6; // font height + margin
    m_max_lines = (int16_t) (Filer::getSize().y / m_line_height);
    if (m_max_lines * m_line_height < Filer::getSize().y) {
        m_line_height = (int16_t) (Filer::getSize().y / m_max_lines);
    }

    // add highlight
    p_highlight = new Rectangle({1, 1}, {Filer::getSize().x, (int16_t) (m_line_height + 4)}, true);
    p_highlight->setColor(Red);
    p_highlight->setOutlineColor(YellowLight);
    p_highlight->setOutlineThickness(1);
    Filer::add(p_highlight);

    // add lines
    for (int i = 0; i < m_max_lines; i++) {
        auto line = new Text(3, (int16_t) (m_line_height * i + 6),
                             (int16_t) (Filer::getSize().x - 4), (int16_t) m_line_height, "");
        line->setColor(YellowLight);
        p_lines.push_back(line);
        Filer::add(line);
    }

    //
    p_no_rom_text = new Text((int16_t) (size.x / 2), (int16_t) (size.y / 2),
                             "! NO ROM FOUND !\r\n\r\n    CHECK SDCARD");
    p_no_rom_text->setColor(Red);
    p_no_rom_text->setOrigin(Origin::Center);
    p_no_rom_text->setVisibility(Visibility::Hidden);
    add(p_no_rom_text);

    // set repeat delay for ui
    p_platform->getInput()->setRepeatDelay(INPUT_DELAY_UI);
}

void Filer::load() {
    // load roms lists from sdcard
    for (int i = 0; i < ROMS_FOLDER_COUNT; i++) {
        // the sd card (Linux: the image sd.img)
        m_files[i].load(Core::getRomsPath(i));
        printf("Filer::load: loaded %lu roms from %s\r\n", (unsigned long) m_files[i].size(), Core::getRomsPath(i).c_str());
    }

    // set current browsing directory (core) to latest one
    // (the menu goes through setCore(), which resets the selection: restore the selection after it.
    // lineForCore() maps an unknown/out of range core, e.g. from a corrupt config, to the first line)
    const int savedIndex = Ui::getInstance()->getConfig()->getFilerCurrentCoreIndex();
    Ui::getInstance()->getMenu()->setSelection(
        Menu::lineForCore(Ui::getInstance()->getConfig()->getFilerCurrentCore()));
    setSelection(savedIndex);

    // set no rom message if needed
    const auto &empty = m_files[m_core].empty();
    p_highlight->setVisibility(empty ? Visibility::Hidden : Visibility::Visible);
    p_no_rom_text->setVisibility(empty ? Visibility::Visible : Visibility::Hidden);

    refresh();
}

// The part of a rom that goes to flash: all of it, except a big Neo Geo pack (.neo with its .nev
// part appended at ext_off): only its first ext_off bytes, the core reads the rest from the sd card.
static uint32_t flashLength(const std::string &sdPath) {
    const Io::File f(sdPath);
    const uint32_t size = f.getLength();
    uint8_t hdr[8 + 4 + 16 + 96 + 80 + 16];         // neo_pack_t up to ext_off (neopico core/neo.h)
    if (size > sizeof(hdr) && f.read(0, sizeof(hdr), (char *) hdr) == (int32_t) sizeof(hdr)
        && memcmp(hdr, "NEOPAK1", 8) == 0) {
        uint32_t ext_off;
        memcpy(&ext_off, hdr + sizeof(hdr) - 4, 4);
        if (ext_off && ext_off < size) return ext_off;
    }
    return size;
}

// same size and same first / last 4 KB: the rom in flash is the one on the sd card. The flash copy
// is memory mapped (the copy is contiguous), so only the sd card side is read.
static bool isSameFile(const std::string &sdPath, const std::string &flashPath) {
    const Io::File src(sdPath);
    const Io::File dst(flashPath);
    const uint32_t size = flashLength(sdPath);
    if (!src.isOpen() || !dst.isOpen() || !dst.getPtr() || size == 0 || dst.getLength() != size) return false;
    static char buf[4096];
    const uint32_t chunk = size < sizeof(buf) ? size : sizeof(buf);
    const uint32_t offsets[2] = {0, size - chunk};
    for (const uint32_t offset: offsets) {
        if (src.read(offset, chunk, buf) != (int32_t) chunk) return false;
        if (memcmp(buf, dst.getPtr() + offset, chunk) != 0) return false;
    }
    return true;
}

bool Filer::onInput(const uint16_t &buttons) {
    if (!isVisible() || Ui::getInstance()->getMenu()->isVisible()) return false;

    // moves: setSelection() keeps the selection in the middle of the screen, clamped to the list
    const int count = static_cast<int>(m_files[m_core].size());
    const int index = m_file_index + m_highlight_index;
    if (buttons & (Input::Button::UP | Input::Button::DOWN | Input::Button::LEFT | Input::Button::RIGHT)) {
        if (count > 0) {
            if (buttons & Input::Button::UP) setSelection(index > 0 ? index - 1 : count - 1);     // wraps
            else if (buttons & Input::Button::DOWN) setSelection(index < count - 1 ? index + 1 : 0);
            else if (buttons & Input::Button::LEFT) setSelection(index - m_max_lines);
            else setSelection(index + m_max_lines);
        }
        refresh();
        return true;
    }

    // A: play (resume the saved state), START: new game (the saved state is not resumed)
    if (buttons & (Input::Button::B1 | Input::Button::START) && index < count) {
        const bool newGame = !(buttons & Input::Button::B1);
        const std::string name = m_files[m_core].name(index);
        const std::string path = Core::getRomsPath(m_core) + "/" + name;

        // arcade games: their standalone core (sd:/cores/<ext>.bin) goes to the arcade bank first
        if (m_core == Core::Type::Arcade) {
            Ui::getInstance()->getOverlay()->getInfoBox()->show("Loading core...", 0, p_platform);
            int lastCoreProgress = -1;
            const std::string err = installArcadeCore(name, [this, &lastCoreProgress](const uint8_t progress) {
                if (progress == lastCoreProgress) return;
                lastCoreProgress = progress;
                Ui::getInstance()->getOverlay()->getInfoBox()->show(
                    "Loading core... " + std::to_string(progress) + "%", 0, p_platform);
            });
            if (!err.empty()) {
                printf("Filer: %s\r\n", err.c_str());
                Ui::getInstance()->getOverlay()->getInfoBox()->show(err, 3000, p_platform);
                return true;
            }
        }

        // zipped roms (console systems; arcade packs are never zipped): the rom inside goes to flash
        // decompressed, under its own name (which also names its saves)
        ZipEntry zip;
        const bool zipped = m_core != Core::Type::Arcade && name.size() > 4
                            && strcasecmp(name.c_str() + name.size() - 4, ".zip") == 0;
        if (zipped && !zipFind(path, &zip)) {
            printf("Filer: %s: no rom found in the zip (or zip64 / encrypted / unsupported method)\r\n", path.c_str());
            Ui::getInstance()->getOverlay()->getInfoBox()->show("Unsupported zip file", 3000, p_platform);
            return true;
        }
        const std::string romName = zipped ? zip.name : name;
        const std::string flashPath = "flash:/rom/" + romName;

        // the same rom already in flash (relaunching a game): no copy. Big roms (CPS1 packs are up
        // to 8 MB) take long to write, and every write wears the flash.
        bool inFlash = false;
        const auto list = Io::getList("flash:/rom/");
        if (list.size() == 1 && list[0].name == romName)
            inFlash = zipped ? zipSameAsFile(zip, flashPath) : isSameFile(path, flashPath);

        // remove old rom
        for (auto &f: list) {
            if (inFlash) break;
            printf("Filer: deleting previous rom (%s)\r\n", std::string("flash:/rom/" + f.name).c_str());
            Io::remove("flash:/rom/" + f.name);
        }

        // copy new rom
        if (inFlash) printf("Filer: %s is already in flash\r\n", path.c_str());
        else printf("Filer: %s %s to %s\r\n", zipped ? "unzipping" : "copying", path.c_str(), flashPath.c_str());
        const std::string loading = newGame ? "New game... " : "Loading... ";
        Ui::getInstance()->getOverlay()->getInfoBox()->show(loading, 0, p_platform);
        // redraw on every percent change: the percentage moves by 4 KB / rom size per step, so
        // "every 5%" skipped most updates for many rom sizes (e.g. 7, 14, 21, 28, 35...)
        int lastProgress = -1;
        const auto onProgress = [this, &lastProgress, &loading](const uint8_t progress) {
            if (progress == lastProgress) return;
            lastProgress = progress;
            const std::string msg = loading + std::to_string(progress) + "%";
            Ui::getInstance()->getOverlay()->getInfoBox()->show(msg, 0, p_platform);
        };
        const auto copyRom = [&] {
            return zipped ? zipExtract(path, zip, flashPath, onProgress)
                          : Io::copy(path, flashPath, onProgress, m_core == Core::Type::Arcade ? flashLength(path) : 0);
        };
        auto success = inFlash || copyRom();

        // TODO: fix flash corruption / f_expand / bad code ?
        if (!success) {
            // flash corruption happened, just format flash for now...
            printf("Filer: could not copy rom to flash, formating flash device...\r\n");
            Io::format(Io::Device::Flash);
            Io::create("flash:/rom/");
            lastProgress = -1;
            success = copyRom();
        }

        if (success) {
            printf("Filer: copy done... writing config to flash...\r\n");
            // write config
            Ui::getInstance()->getConfig()->setNewGame(newGame);
            Ui::getInstance()->getConfig()->save();

            // write bootloader "config"
            // a whole flash sector: static (4 KB would overflow the core 0 stack) and zeroed
            static char magic[FLASH_SECTOR_SIZE];
            memset(magic, 0, sizeof(magic));
            if (m_core == Core::Type::Nes) {
                strcpy(magic, "NES");
            } else if (m_core == Core::Type::Gb) {
                strcpy(magic, "GB");
            } else if (m_core == Core::Type::Genesis) {
                strcpy(magic, "MD");
            } else if (m_core == Core::Type::Snes) {
                strcpy(magic, "SNES");
            } else if (m_core == Core::Type::Pce) {
                strcpy(magic, "PCE");
            } else if (m_core == Core::Type::Ngp) {
                strcpy(magic, "NGP");
            } else if (m_core == Core::Type::Lynx) {
                strcpy(magic, "LYNX");
            } else if (m_core == Core::Type::Arcade) {
                strcpy(magic, "ARCADE");
            } else {
                strcpy(magic, "SMS");
            }
            io_flash_write_sector(FLASH_TARGET_OFFSET_CONFIG, (const uint8_t *) magic);

            printf("Filer: done... rebooting to bootloader...\r\n");
            m_done = true;
            return true;
        }

        printf("Filer: failed to load rom (%s)\r\n", path.c_str());
        Ui::getInstance()->getOverlay()->getInfoBox()->show("Loading failed: check the sd card", 2500, p_platform);
        Ui::getInstance()->getOverlay()->getInfoBox()->hide();
    }

    return Widget::onInput(buttons);
}

void Filer::refresh() {
    // update "lines"
    for (int i = 0; i < m_max_lines; i++) {
        if (m_file_index + i >= m_files[m_core].size()) {
            p_lines[i]->setVisibility(Visibility::Hidden);
        } else {
            p_lines[i]->setVisibility(Visibility::Visible);
            p_lines[i]->setString(m_files[m_core].name(i + m_file_index));
            if (i == m_highlight_index) {
                p_lines[i]->setColor(Yellow);
                p_lines[i]->setScroll(true);
                p_highlight->setPosition(p_highlight->getPosition().x, (int16_t) (p_lines[i]->getPosition().y - 5));
            } else {
                p_lines[i]->setColor(YellowLight);
                p_lines[i]->setScroll(false);
            }
        }
    }

    // set config
    Ui::getInstance()->getConfig()->setFilerCurrentCoreIndex(m_file_index + m_highlight_index);
}

void Filer::setSelection(int index) {
    const int count = static_cast<int>(m_files[m_core].size());
    if (count <= 0) {
        m_file_index = 0;
        m_highlight_index = 0;
        return;
    }
    if (index < 0) index = 0;
    if (index >= count) index = count - 1;

    // first visible line: the selection in the middle of the screen, clamped to the list
    const int lines = count < m_max_lines ? count : m_max_lines;
    int first = index - m_max_lines / 2;
    if (first > count - lines) first = count - lines;
    if (first < 0) first = 0;
    m_file_index = first;
    m_highlight_index = index - first;
}

void Filer::setCore(const Core::Type &core) {
    m_core = core;
    m_file_index = 0;
    m_highlight_index = 0;

    const auto &empty = m_files[m_core].empty();
    p_highlight->setVisibility(empty ? Visibility::Hidden : Visibility::Visible);
    p_no_rom_text->setVisibility(empty ? Visibility::Visible : Visibility::Hidden);

    Ui::getInstance()->getConfig()->setFilerCurrentCores(static_cast<uint8_t>(core));

    refresh();
}
