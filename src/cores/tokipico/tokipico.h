//
// tokipico (Toki, TAD 1989) arcade core for retropico (RP2350 and Linux only)
//

#ifndef RETROPICO_TOKIPICO_H
#define RETROPICO_TOKIPICO_H

#include "core.h"

namespace retropico {
    class TOKIPico final : public Core {
    public:
        explicit TOKIPico(const p2d::Display::Settings &displaySettings);

        bool loop() override;

        void close() override;

        bool loadRom(const p2d::Io::File &file) override;
    };
}

#endif //RETROPICO_TOKIPICO_H
