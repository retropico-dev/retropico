//
// konpico (Konami 1991 board: Sunset Riders, Turtles in Time) arcade core for retropico (RP2350 and Linux only)
//

#ifndef RETROPICO_KONPICO_H
#define RETROPICO_KONPICO_H

#include "core.h"

namespace retropico {
    class KonPico final : public Core {
    public:
        explicit KonPico(const p2d::Display::Settings &displaySettings);

        bool loop() override;

        void close() override;

        bool loadRom(const p2d::Io::File &file) override;
    };
}

#endif //RETROPICO_KONPICO_H
