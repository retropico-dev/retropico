//
// neopico (SNK Neo Geo AES) arcade core for retropico (RP2350 and Linux only)
//

#ifndef RETROPICO_NEOPICO_H
#define RETROPICO_NEOPICO_H

#include "core.h"

namespace retropico {
    class NeoPico final : public Core {
    public:
        explicit NeoPico(const p2d::Display::Settings &displaySettings);

        bool loop() override;

        void close() override;

        bool loadRom(const p2d::Io::File &file) override;
    };
}

#endif //RETROPICO_NEOPICO_H
