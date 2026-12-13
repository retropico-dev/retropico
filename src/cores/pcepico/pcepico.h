//
// pcepico (PC Engine / TurboGrafx-16) core for retropico
//

#ifndef RETROPICO_PCEPICO_H
#define RETROPICO_PCEPICO_H

#include "core.h"

namespace retropico {
    class PCEPico final : public Core {
    public:
        explicit PCEPico(const p2d::Display::Settings &displaySettings);

        bool loop() override;

        void close() override;

        bool loadRom(const p2d::Io::File &file) override;
    };
}

#endif //RETROPICO_PCEPICO_H
