//
// gbpico (Game Boy / Game Boy Color) core for retropico
//

#ifndef RETROPICO_GBPICO_H
#define RETROPICO_GBPICO_H

#include "core.h"

namespace retropico {
    class GBPico final : public Core {
    public:
        explicit GBPico(const p2d::Display::Settings &displaySettings);

        bool loop() override;

        void close() override;

        bool loadRom(const p2d::Io::File &file) override;
    };
}

#endif //RETROPICO_GBPICO_H
