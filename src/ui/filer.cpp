//
// Created by cpasjuste on 14/06/23.
//

#include "main.h"
#include "filer.h"
#include "retropico_colors.h"
#include "../bootloader/bootloader.h"
#include "zip.h"
#include "retropico_boot.h"
#include "retropico_theme.h"
#include <strings.h>

#include <algorithm>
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
    m_max_lines = (size.y - 4) / Theme::rowH;
    if (m_max_lines < 1) m_max_lines = 1;

    // set repeat delay for ui
    p_platform->getInput()->setRepeatDelay(INPUT_DELAY_UI);
}

// the lists of games of all systems, in the settings: after the systems
#define LIST_ID 0x40

// "Metal Slug.NEO" -> "neo"
static std::string extension(const char *file) {
    const char *dot = strrchr(file, '.');
    std::string ext = dot ? dot + 1 : "";
    for (auto &c: ext) c = (char) tolower((unsigned char) c);
    return ext;
}

int Filer::count() const {
    if (m_list != System) return (int) m_view.size();
    if (m_core == Core::Type::Arcade && !m_arcade_filter.empty()) return (int) m_arcade_view.size();
    return (int) m_files[m_core].size();
}

Filer::Game Filer::game(int index) const {
    if (m_list != System) return m_view[index];
    if (m_core == Core::Type::Arcade && !m_arcade_filter.empty()) index = m_arcade_view[index];
    return {(uint8_t) m_core, (uint16_t) index};
}

const char *Filer::gameName(int index) const {
    const Game g = game(index);
    return m_files[g.core].name(g.index);
}

bool Filer::isFavorite(const Game &game) const {
    return std::find(m_favorites.begin(), m_favorites.end(), game) != m_favorites.end();
}

void Filer::updateLibrary() {
    const auto resolve = [this](const std::vector<std::string> &keys, std::vector<Game> &games) {
        games.clear();
        for (const auto &key: keys) {
            std::string name;
            const int core = Library::parse(key, &name);
            const int index = core >= 0 ? m_files[core].find(name.c_str()) : -1;
            if (index >= 0) games.push_back({(uint8_t) core, (uint16_t) index});
        }
    };
    resolve(m_library.recent(), m_recent);
    resolve(m_library.favorites(), m_favorites);
    std::sort(m_favorites.begin(), m_favorites.end(), [this](const Game &a, const Game &b) {
        const int c = RomList::compare(m_files[a.core].name(a.index), m_files[b.core].name(b.index));
        return c ? c < 0 : a.core < b.core;
    });
}

void Filer::toggleFavorite(int index) {
    const Game g = game(index);
    const bool on = !isFavorite(g);
    if (!m_library.setFavorite(Library::key(g.core, gameName(index)), on)) {
        Ui::getInstance()->showMessage(on && m_library.favorites().size() >= Library::MAX_FAVORITES
                                       ? "The favorites list is full" : "Could not write to the SD card", 3000);
        return;
    }
    // (the list of favorites on screen stays as it is until it is opened again: B again puts the game back)
    updateLibrary();
}

void Filer::setArcadeFilter(const std::string &ext) {
    m_arcade_view.clear();
    m_arcade_filter.clear();
    // no such games (any more): all of them
    for (const auto &core: m_arcade_cores) {
        if (core.ext != ext) continue;
        m_arcade_filter = ext;
        m_arcade_view.reserve(core.count);
        for (size_t i = 0; i < m_files[Core::Type::Arcade].size(); i++)
            if (extension(m_files[Core::Type::Arcade].name(i)) == ext) m_arcade_view.push_back((uint16_t) i);
    }
    Ui::getInstance()->getConfig()->setArcadeFilter(m_arcade_filter);
}

void Filer::load() {
    // load roms lists from sdcard
    for (int i = 0; i < ROMS_FOLDER_COUNT; i++) {
        if (!Core::isAvailable(i)) continue;
        // the sd card (Linux: the image sd.img)
        m_files[i].load(Core::getRomsPath(i));
        printf("Filer::load: loaded %lu roms from %s\r\n", (unsigned long) m_files[i].size(), Core::getRomsPath(i).c_str());
    }

    // back to the last system and game (lineForCore() maps an unknown core, e.g. from a corrupt
    // config, to NES)
    const int savedIndex = Ui::getInstance()->getConfig()->getFilerCurrentCoreIndex();
    // the arcade cores that have games
    for (size_t i = 0; i < m_files[Core::Type::Arcade].size(); i++) {
        const std::string ext = extension(m_files[Core::Type::Arcade].name(i));
        auto it = std::find_if(m_arcade_cores.begin(), m_arcade_cores.end(),
                               [&ext](const ArcadeCore &c) { return c.ext >= ext; });
        if (it == m_arcade_cores.end() || it->ext != ext) it = m_arcade_cores.insert(it, {ext, 0});
        it->count++;
    }
    setArcadeFilter(Ui::getInstance()->getConfig()->getArcadeFilter());
    m_library.load();
    updateLibrary();
    const int saved = Ui::getInstance()->getConfig()->getFilerCurrentCore();
    if (saved == LIST_ID + Recent || saved == LIST_ID + Favorites) setList((List) (saved - LIST_ID));
    else setCore(Menu::coreForLine(Menu::lineForCore(saved)));
    setSelection(savedIndex);
}

std::string Filer::getPositionText() const {
    if (!count()) return "";
    return std::to_string(m_index + 1) + "/" + std::to_string(count());
}

// The part of a rom that goes to flash: all of it, except a big Neo Geo, CPS2 or System 18 pack, which has a
// second part at ext_off: only its first ext_off bytes, the core reads the rest from the sd card.
static uint32_t flashLength(const std::string &sdPath) {
    const Io::File f(sdPath);
    const uint32_t size = f.getLength();
    uint8_t hdr[244];
    if (size > sizeof(hdr) && f.read(0, sizeof(hdr), (char *) hdr) == (int32_t) sizeof(hdr)
        && (memcmp(hdr, "NEOPAK1", 8) == 0 || memcmp(hdr, "S18PAK1", 8) == 0 || memcmp(hdr, "CPS2PAK2", 8) == 0)) {
        uint32_t ext_off;
        // where it is in neo_pack_t (neopico core/neo.h), s18_pack_t (s18pico core/s18.h) and cps_pack_t
        // (cpspico core/cps1.h: bank_sizes[1], see core/cps2/cps2.h)
        memcpy(&ext_off, hdr + (hdr[0] == 'S' ? 196 : hdr[0] == 'C' ? 240 : 216), 4);
        if (ext_off && ext_off < size) return ext_off;
    }
    return size;
}

// same size and same 4 KB at 64 places from the first to the last ones (all of a rom up to 256 KB): the rom in flash is the one on the
// sd card (and not an older version of it, or a copy that was interrupted). The flash copy is memory mapped
// (the copy is contiguous), so only the sd card side is read.
static bool isSameFile(const std::string &sdPath, const std::string &flashPath) {
    const Io::File src(sdPath);
    const Io::File dst(flashPath);
    const uint32_t size = flashLength(sdPath);
    if (!src.isOpen() || !dst.isOpen() || !dst.getPtr() || size == 0 || dst.getLength() != size) return false;
    static char buf[4096];
    const uint32_t chunk = size < sizeof(buf) ? size : sizeof(buf);
    const uint32_t n = std::min<uint32_t>(64, (size + chunk - 1) / chunk);
    for (uint32_t i = 0; i < n; i++) {
        const auto offset = n > 1 ? (uint32_t) ((uint64_t) (size - chunk) * i / (n - 1)) : 0;
        if (src.read(offset, chunk, buf) != (int32_t) chunk) return false;
        if (memcmp(buf, dst.getPtr() + offset, chunk) != 0) return false;
    }
    return true;
}

void Filer::onUpdate(Time delta) {
    // (onInput() is not called for a release)
    if (!(p_platform->getInput()->getRawButtons() & Input::Button::B2)) m_favorite_held = false;
    Widget::onUpdate(delta);
}

bool Filer::onInput(const uint16_t &buttons) {
    if (!isVisible()) return false;

    const int count = this->count();
    if (buttons & (Input::Button::UP | Input::Button::DOWN | Input::Button::LEFT | Input::Button::RIGHT)) {
        if (count > 0) {
            if (buttons & Input::Button::UP) setSelection(m_index > 0 ? m_index - 1 : count - 1);     // wraps
            else if (buttons & Input::Button::DOWN) setSelection(m_index < count - 1 ? m_index + 1 : 0);
            else if (buttons & Input::Button::LEFT) setSelection(m_index - m_max_lines);
            else setSelection(m_index + m_max_lines);
        }
        return true;
    }

    // A: play (resumes the saved state, unless that setting is off), START: new game
    if (buttons & (Input::Button::B1 | Input::Button::START) && m_index < count) {
        const bool newGame = !(buttons & Input::Button::B1) || !Ui::getInstance()->getConfig()->getAutoLoadState();
        launch(m_index, newGame);
        return true;
    }

    // B: favorite or not
    if (buttons & Input::Button::B2) {
        if (!m_favorite_held && m_index < count) toggleFavorite(m_index);
        m_favorite_held = true;
        return true;
    }

    return Widget::onInput(buttons);
}

// the name shown: no extension (a zip gets a tag instead)
static std::string displayName(const char *file, bool *zip) {
    std::string name = file;
    const auto dot = name.rfind('.');
    *zip = dot != std::string::npos && strcasecmp(name.c_str() + dot, ".zip") == 0;
    if (dot != std::string::npos && dot > 0) name.resize(dot);
    return name;
}

void Filer::launch(int index, bool newGame) {
        const std::string name = gameName(index);
        const int core = game(index).core;
        const std::string path = Core::getRomsPath(core) + "/" + name;

        // arcade games: their standalone core (sd:/cores/<ext>.bin) goes to the arcade bank first
        if (core == Core::Type::Arcade) {
            Ui::getInstance()->showLoading("Installing the arcade core...", 0);
            int lastCoreProgress = -1;
            const std::string err = installArcadeCore(name, [&lastCoreProgress](const uint8_t progress) {
                if (progress == lastCoreProgress) return;
                lastCoreProgress = progress;
                Ui::getInstance()->showLoading("Installing the arcade core...", progress);
            });
            if (!err.empty()) {
                printf("Filer: %s\r\n", err.c_str());
                Ui::getInstance()->showMessage(err, 4000);
                return;
            }
        }

        // zipped roms (console systems; arcade packs are never zipped): the rom inside goes to flash
        // decompressed, under its own name (which also names its saves)
        ZipEntry zip;
        const bool zipped = core != Core::Type::Arcade && name.size() > 4
                            && strcasecmp(name.c_str() + name.size() - 4, ".zip") == 0;
        if (zipped && !zipFind(path, &zip)) {
            printf("Filer: %s: no rom found in the zip (or zip64 / encrypted / unsupported method)\r\n", path.c_str());
            Ui::getInstance()->showMessage("Unsupported zip file", 3000);
            return;
        }
        const std::string romName = zipped ? zip.name : name;
        const std::string flashPath = "flash:/rom/" + romName;

        // the same rom already in flash (relaunching a game): no copy. Big roms (CPS1 packs are up
        // to 8 MB) take long to write, and every write wears the flash.
        bool inFlash = false;
        const auto list = Io::getList("flash:/rom/");
        if (list.size() == 1 && list[0].name == romName)
            inFlash = zipped ? zipSameAsFile(zip, flashPath) : isSameFile(path, flashPath);

        // nothing is touched in the flash for a game that can't be read, or never fits
        const uint32_t size = zipped ? zip.size : flashLength(path);
        if (!inFlash && (size == 0 || size >= io_flash_get_size())) {
            printf("Filer: %s: %lu bytes, not loaded\r\n", path.c_str(), (unsigned long) size);
            Ui::getInstance()->showMessage(size ? "This game is too big for the flash"
                                                : "Loading failed: check the SD card", 4000);
            return;
        }

        // remove old rom
        for (auto &f: list) {
            if (inFlash) break;
            printf("Filer: deleting previous rom (%s)\r\n", std::string("flash:/rom/" + f.name).c_str());
            Io::remove("flash:/rom/" + f.name);
        }

        // copy new rom
        if (inFlash) printf("Filer: %s is already in flash\r\n", path.c_str());
        else printf("Filer: %s %s to %s\r\n", zipped ? "unzipping" : "copying", path.c_str(), flashPath.c_str());
        bool zipTag;
        const std::string loading = (newGame ? "New game: " : "Loading ") + displayName(name.c_str(), &zipTag);
        Ui::getInstance()->showLoading(loading, inFlash ? 100 : 0);
        // redraw on every percent change: the percentage moves by 4 KB / rom size per step, so
        // "every 5%" skipped most updates for many rom sizes (e.g. 7, 14, 21, 28, 35...)
        int lastProgress = -1;
        const auto onProgress = [&lastProgress, &loading](const uint8_t progress) {
            if (progress == lastProgress) return;
            lastProgress = progress;
            Ui::getInstance()->showLoading(loading, progress);
        };
        const auto copyRom = [&] {
            return zipped ? zipExtract(path, zip, flashPath, onProgress)
                          : Io::copy(path, flashPath, onProgress, core == Core::Type::Arcade ? flashLength(path) : 0);
        };
        // the space for the whole file is reserved first: a copy that failed with it stopped on the sd card (or
        // a damaged zip), nothing to change in the flash for that
        const auto noRoom = [&] { return Io::File(flashPath).getLength() != size; };
        auto success = inFlash || copyRom();

        // No contiguous room: the biggest games take nearly all of "flash:", any other file in its middle is in
        // the way. Nothing there is precious: the Neo Geo Pocket core copies its BIOS from the sd card again, and
        // config.bin was the settings file of older versions.
        bool full = false;
        if (!success && noRoom()) {
            printf("Filer: could not copy rom to flash, removing the other files...\r\n");
            for (const char *file: {"flash:/bios/ngp.bin", "flash:/bios", "flash:/config.bin"}) Io::remove(file);
            Io::remove(flashPath);
            lastProgress = -1;
            success = copyRom();
            // a corrupt file system
            if (!success && noRoom()) {
                printf("Filer: could not copy rom to flash, formating flash device...\r\n");
                Io::format(Io::Device::Flash);
                Io::create("flash:/rom/");
                lastProgress = -1;
                success = copyRom();
                full = !success && noRoom();
            }
        }

        if (success) {
            printf("Filer: copy done... writing config to flash...\r\n");
            m_library.played(Library::key(core, name));
            if (m_list == Recent) Ui::getInstance()->getConfig()->setFilerCurrentCoreIndex(0);  // it is the first now
            // write config
            Ui::getInstance()->getConfig()->setNewGame(newGame);
            Ui::getInstance()->getConfig()->save();

            // the core the bootloader starts, and the game (shown by its menu)
            static const char *magics[ROMS_FOLDER_COUNT] = {
                "NES", "GB", "SMS", "SMS", "MD", "SNES", "PCE", "NGP", "LYNX", "ARCADE"
            };
            Boot::setCore(magics[core], displayName(romName.c_str(), &zipTag));

            printf("Filer: done... rebooting to bootloader...\r\n");
            m_done = true;
            return;
        }

        printf("Filer: failed to load rom (%s)\r\n", path.c_str());
        Io::remove(flashPath);      // never an incomplete rom
        Ui::getInstance()->showMessage(full ? "This game is too big for the flash"
                                       : zipped ? "Loading failed: damaged zip file?"
                                       : "Loading failed: check the SD card", 4000);
}

// the system of a game, in 4 letters
static std::string systemTag(int core, const char *file) {
    static const char *tags[ROMS_FOLDER_COUNT] = {"NES", "GB", "SMS", "GG", "MD", "SNES", "PCE", "NGP", "LYNX", "ARC"};
    if (core != Core::Type::Arcade) return tags[core];
    std::string ext = extension(file);
    if (ext == "cps") return "CPS1";
    if (ext == "cp2") return "CPS2";
    if (ext == "tok") return "TOKI";
    for (auto &c: ext) c = (char) toupper((unsigned char) c);
    return ext.substr(0, 4);
}

#define STAR_W 7

static void drawStar(Display *d, int16_t x, int16_t y, uint16_t color) {
    static const uint8_t star[STAR_W] = {0x08, 0x08, 0x7f, 0x3e, 0x1c, 0x36, 0x22};
    for (int16_t r = 0; r < STAR_W; r++)
        for (int16_t c = 0; c < STAR_W; c++)
            if (star[r] >> (STAR_W - 1 - c) & 1) d->drawFastHLine((int16_t) (x + c), (int16_t) (y + r), 1, color);
}

void Filer::onDraw(const Utility::Vec4i &bounds) {
    auto d = p_platform->getDisplay();
    const int count = this->count();

    if (count == 0 && m_list != System) {
        const int16_t cy = (int16_t) (bounds.y + bounds.h / 2);
        Theme::textCentered((int16_t) (Theme::W / 2), (int16_t) (cy - Theme::CH * (Theme::big ? 3 : 2)),
                            m_list == Recent ? "NOTHING PLAYED" : "NO FAVORITES", NeonPink, Theme::big ? 2 : 1);
        Theme::textCentered((int16_t) (Theme::W / 2), (int16_t) (cy + 2),
                            m_list == Recent ? Theme::big ? "The last games will be here" : "no game yet"
                                             : Theme::big ? "Press B on a game to add it" : "B: add a game",
                            TextDim);
        Widget::onDraw(bounds);
        return;
    }
    if (count == 0) {
        // nothing for this system: where to put games
        const int16_t cy = (int16_t) (bounds.y + bounds.h / 2);
        Theme::textCentered((int16_t) (Theme::W / 2), (int16_t) (cy - Theme::CH * (Theme::big ? 3 : 2)),
                            "NO GAMES FOUND", NeonPink, Theme::big ? 2 : 1);
        Theme::textCentered((int16_t) (Theme::W / 2), (int16_t) (cy + 2), Theme::big ? "Copy your games to" : "copy games to",
                            TextDim);
        Theme::textCentered((int16_t) (Theme::W / 2), (int16_t) (cy + Theme::CH + 6),
                            Core::getRomsPath(m_core) + "/", NeonCyan);
        Widget::onDraw(bounds);
        return;
    }

    const int16_t sbw = Theme::big ? 4 : 2;                     // scroll bar
    const int16_t x0 = (int16_t) (bounds.x + (Theme::big ? 4 : 1));
    const int16_t w = (int16_t) (bounds.w - sbw - (Theme::big ? 8 : 3));
    const int16_t y0 = (int16_t) (bounds.y + 2);
    const int lines = std::min(count - m_first, m_max_lines);
    for (int i = 0; i < lines; i++) {
        const int index = m_first + i;
        const int16_t y = (int16_t) (y0 + i * Theme::rowH);
        const int16_t ty = (int16_t) (y + (Theme::rowH - Theme::CH) / 2 + (Theme::big ? 1 : 0));
        const bool sel = index == m_index;
        bool zip;
        const Game g = game(index);
        const std::string name = displayName(gameName(index), &zip);
        int16_t tx = (int16_t) (x0 + (Theme::big ? 10 : 8));
        int16_t tw = (int16_t) (w - (tx - x0) - 2);
        // at the right: the system in the lists of all systems, or a zip; a star for the favorites
        const std::string tag = !Theme::big ? "" : m_list != System ? systemTag(g.core, gameName(index)) : zip ? "ZIP" : "";
        const bool star = isFavorite(g);
        int16_t right = (int16_t) (x0 + w - 4);
        const int16_t tagX = right;
        if (!tag.empty()) right = (int16_t) (right - Theme::textWidth(tag) - 6);
        const int16_t starX = (int16_t) (right - STAR_W);
        if (star) right = (int16_t) (starX - 4);
        tw = std::min(tw, (int16_t) (right - tx));
        if (sel) {
            d->fillRect(x0, y, w, Theme::rowH, SelectBg);
            d->drawFastHLine(x0, y, w, NeonPink);
            d->drawFastHLine(x0, (int16_t) (y + Theme::rowH - 1), w, NeonPink);
            d->fillRect(x0, y, Theme::big ? 3 : 2, Theme::rowH, NeonCyan);
            Theme::textClipped(tx, ty, tw, name, TextLight, m_select_clock.getElapsedTime().asMilliseconds());
        } else {
            if (index & 1) d->fillRect(x0, y, w, Theme::rowH, RowAlt);
            Theme::textClipped(tx, ty, tw, name, Theme::blend(TextDim, TextLight, 110));
        }
        if (!tag.empty()) Theme::textRight(tagX, ty, tag, sel ? NeonYellow : m_list != System ? Theme::blend(NeonCyan, Night, 110) : Grid);
        if (star) drawStar(d, starX, ty, NeonYellow);
    }

    // scroll bar
    const int16_t sx = (int16_t) (bounds.x + bounds.w - sbw - (Theme::big ? 2 : 0));
    const int16_t sh = (int16_t) (m_max_lines * Theme::rowH);
    d->fillRect(sx, y0, sbw, sh, Grid);
    if (count > m_max_lines) {
        const int16_t th = (int16_t) std::max(6, sh * m_max_lines / count);
        const int16_t ty = (int16_t) (y0 + (sh - th) * m_first / (count - m_max_lines));
        d->fillRect(sx, ty, sbw, th, NeonCyan);
    } else {
        d->fillRect(sx, y0, sbw, sh, NeonCyan);
    }

    Widget::onDraw(bounds);
}

void Filer::setSelection(int index) {
    const int count = this->count();
    if (count <= 0) {
        m_index = m_first = 0;
        return;
    }
    if (index < 0) index = 0;
    if (index >= count) index = count - 1;
    if (index != m_index) m_select_clock.restart();
    m_index = index;

    // first visible line: the selection in the middle of the screen, clamped to the list
    const int lines = count < m_max_lines ? count : m_max_lines;
    int first = index - m_max_lines / 2;
    if (first > count - lines) first = count - lines;
    if (first < 0) first = 0;
    m_first = first;

    Ui::getInstance()->getConfig()->setFilerCurrentCoreIndex(m_index);
}

void Filer::setList(List list) {
    if (list == System) return setCore(m_core);
    m_list = list;
    m_view = list == Recent ? m_recent : m_favorites;
    m_index = m_first = 0;
    m_select_clock.restart();
    Ui::getInstance()->getConfig()->setFilerCurrentCores((uint8_t) (LIST_ID + list));
    setSelection(0);
}

void Filer::setCore(const Core::Type &core) {
    m_list = System;
    m_core = core;
    m_index = m_first = 0;
    m_select_clock.restart();
    Ui::getInstance()->getConfig()->setFilerCurrentCores(static_cast<uint8_t>(core));
    setSelection(0);
}
