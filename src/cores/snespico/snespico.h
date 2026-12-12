//
// snespico (Super Nintendo) core for retropico (RP2350 and Linux only)
//

#ifndef RETROPICO_SNESPICO_H
#define RETROPICO_SNESPICO_H

#include "core.h"

namespace retropico {
    class SNESPico final : public Core {
    public:
        explicit SNESPico(const p2d::Display::Settings &displaySettings);

        bool loop() override;

        void close() override;

        bool loadRom(const p2d::Io::File &file) override;
    };
}

#endif //RETROPICO_SNESPICO_H
