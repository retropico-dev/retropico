//
// snespico (Super Nintendo) core for retropico (RP2040: small build of the core, see snespico.cpp)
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

    protected:
        [[nodiscard]] const char *screenMode() const override;

        void nextScreenMode() override;
    };
}

#endif //RETROPICO_SNESPICO_H
