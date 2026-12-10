//
// mdpico (Mega Drive / Genesis) core for retropico
//

#ifndef RETROPICO_MDPICO_H
#define RETROPICO_MDPICO_H

#include "core.h"

namespace retropico {
    class MDPico final : public Core {
    public:
        explicit MDPico(const p2d::Display::Settings &displaySettings);

        bool loop() override;

        void close() override;

        bool loadRom(const p2d::Io::File &file) override;
    };
}

#endif //RETROPICO_MDPICO_H
