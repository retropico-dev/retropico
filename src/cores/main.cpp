/**
 * Copyright (C) 2023 by cpasjuste <cpasjuste@gmail.com>
 *
 * Permission to use, copy, modify, and/or distribute this software for any
 * purpose with or without fee is hereby granted.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES WITH
 * REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY
 * AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT,
 * INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM
 * LOSS OF USE, DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR
 * OTHER TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR
 * PERFORMANCE OF THIS SOFTWARE.
 */

#include "main.h"
#include "retropico_overlay.h"

using namespace retropico;
using namespace p2d;

#ifdef MB_SAMEBOY
static Display::Settings ds{
    .displaySize = {240, 240},
    .renderSize = {240, 240},
    .renderBounds = {0, 0, 240, 240},
    .bufferingMode = Display::Buffering::None,
    .format = Display::Format::RGB565
};
#elif defined(MB_SMSPICO) || defined(MB_MDPICO) || defined(MB_SNESPICO) || defined(MB_NESPICO) || defined(MB_PCEPICO) || defined(MB_GBPICO) || defined(MB_NGPPICO) || defined(MB_LYNXPICO) || defined(MB_CPSPICO) || defined(MB_TOKIPICO)
#ifndef DISPLAY_WIDTH
#define DISPLAY_WIDTH 240
#define DISPLAY_HEIGHT 240
#endif
// direct draw: lines are streamed to the display (cropped to its width)
static Display::Settings ds{
    .displaySize = {DISPLAY_WIDTH, DISPLAY_HEIGHT},
    .renderSize = {DISPLAY_WIDTH, DISPLAY_HEIGHT},
    .renderBounds = {0, 0, DISPLAY_WIDTH, DISPLAY_HEIGHT},
    .bufferingMode = Display::Buffering::None,
    .format = Display::Format::RGB565
};
#endif

int main() {
    const auto core = new MBCore(ds);

    // retrieve rom from flash
    // the rom the ui copied to flash; debug builds with a rom embedded in the firmware
    // (romfs/rom.bin, see the cores' CMakeLists.txt) run that one instead
    std::string path;
#ifndef NDEBUG
    if (Io::fileExists("res:/romfs/rom.bin")) path = "res:/romfs/rom.bin";
#endif
    if (path.empty()) {
        const auto list = Io::getList("flash:/rom/");
        if (list.empty()) {
            core->getOverlay()->getInfoBox()->show("OOPS: ROM COULD NOT BE LOADED...", 1000 * 5, core);
            core->reboot(FLASH_MAGIC_UI);
            return 1;
        }
        path = "flash:/rom/" + list[0].name;
    }
    Io::File file{path};

    if (!core->loadRom(file)) {
        core->getOverlay()->getInfoBox()->show("OOPS: ROM COULD NOT BE LOADED...", 1000 * 5, core);
        // reboot to ui
        core->reboot(FLASH_MAGIC_UI);
        return 1;
    }

    // emulation loop
    while (core->loop()) {
    }

    // save...
    core->getConfig()->save();

    // cleanly close core (handle saves and such)
    core->close();

    // reboot to ui
    core->reboot(FLASH_MAGIC_UI);

    // unreachable
    delete (core);

    return 0;
}
