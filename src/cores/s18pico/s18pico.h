//
// s18pico (Sega System 18: Shadow Dancer, Moonwalker) arcade core for retropico (RP2350 and Linux only)
//

#ifndef RETROPICO_S18PICO_H
#define RETROPICO_S18PICO_H

#include "core.h"

namespace retropico {
    class S18Pico final : public Core {
    public:
        explicit S18Pico(const p2d::Display::Settings &displaySettings);

        bool loop() override;

        void close() override;

        bool loadRom(const p2d::Io::File &file) override;
    };
}

#endif //RETROPICO_S18PICO_H
