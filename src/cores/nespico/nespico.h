//
// nespico (NES / Famicom) core for retropico
//

#ifndef RETROPICO_NESPICO_H
#define RETROPICO_NESPICO_H

#include "core.h"

namespace retropico {
    class NESPico final : public Core {
    public:
        explicit NESPico(const p2d::Display::Settings &displaySettings);

        bool loop() override;

        void close() override;

        bool loadRom(const p2d::Io::File &file) override;
    };
}

#endif //RETROPICO_NESPICO_H
