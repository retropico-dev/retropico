//
// lynxpico (Atari Lynx) core for retropico
//

#ifndef RETROPICO_LYNXPICO_H
#define RETROPICO_LYNXPICO_H

#include "core.h"

namespace retropico {
    class LynxPico final : public Core {
    public:
        explicit LynxPico(const p2d::Display::Settings &displaySettings);

        bool loop() override;

        void close() override;

        bool loadRom(const p2d::Io::File &file) override;

    protected:
        [[nodiscard]] const char *screenMode() const override;

        void nextScreenMode() override;

        [[nodiscard]] int pictureHeight(int lines) const override;
    };
}

#endif //RETROPICO_LYNXPICO_H
