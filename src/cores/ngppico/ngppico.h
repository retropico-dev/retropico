//
// ngppico (Neo Geo Pocket / Pocket Color) core for retropico
//

#ifndef RETROPICO_NGPPICO_H
#define RETROPICO_NGPPICO_H

#include "core.h"

namespace retropico {
    class NGPPico final : public Core {
    public:
        explicit NGPPico(const p2d::Display::Settings &displaySettings);

        bool loop() override;

        void close() override;

        bool loadRom(const p2d::Io::File &file) override;
    };
}

#endif //RETROPICO_NGPPICO_H
