//
// s16pico (Sega System 16: Golden Axe, Altered Beast, Shinobi...) arcade core for retropico (RP2350 and Linux only)
//

#ifndef RETROPICO_S16PICO_H
#define RETROPICO_S16PICO_H

#include "core.h"

namespace retropico {
    class S16Pico final : public Core {
    public:
        explicit S16Pico(const p2d::Display::Settings &displaySettings);

        bool loop() override;

        void close() override;

        bool loadRom(const p2d::Io::File &file) override;
    };
}

#endif //RETROPICO_S16PICO_H
