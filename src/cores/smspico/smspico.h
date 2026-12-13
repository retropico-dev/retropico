//
// smspico (Master System / Game Gear) core for retropico
//

#ifndef RETROPICO_SMSPICO_H
#define RETROPICO_SMSPICO_H

#include "core.h"

namespace retropico {
    class SMSPico final : public Core {
    public:
        explicit SMSPico(const p2d::Display::Settings &displaySettings);

        bool loadRom(const p2d::Io::File &file) override;

        bool loop() override;

        void close() override;
    };
}

#endif //RETROPICO_SMSPICO_H
