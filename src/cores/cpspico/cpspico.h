//
// cpspico (Capcom CPS1 / CPS1.5) core for retropico (RP2350 and Linux only)
//

#ifndef RETROPICO_CPSPICO_H
#define RETROPICO_CPSPICO_H

#include "core.h"

namespace retropico {
    class CPSPico final : public Core {
    public:
        explicit CPSPico(const p2d::Display::Settings &displaySettings);

        bool loop() override;

        void close() override;

        bool loadRom(const p2d::Io::File &file) override;
    };
}

#endif //RETROPICO_CPSPICO_H
