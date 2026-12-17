//
// ssrpico (Sunset Riders, Konami 1991) arcade core for retropico (RP2350 and Linux only)
//

#ifndef RETROPICO_SSRPICO_H
#define RETROPICO_SSRPICO_H

#include "core.h"

namespace retropico {
    class SSRPico final : public Core {
    public:
        explicit SSRPico(const p2d::Display::Settings &displaySettings);

        bool loop() override;

        void close() override;

        bool loadRom(const p2d::Io::File &file) override;
    };
}

#endif //RETROPICO_SSRPICO_H
