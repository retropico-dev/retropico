//
// Release region from a rom file name
//
#ifndef RETROPICO_REGION_H
#define RETROPICO_REGION_H

#include <string>

namespace retropico {
    // A 50 Hz (PAL) release, going by its No-Intro / GoodTools file name: its region tag lists PAL
    // countries only ("Game (Europe).nes", "Game (France).nes", "Game (Europe, Australia).nes",
    // "Game (E).nes"). A release for NTSC countries too ("(USA, Europe)", "(World)", "(JUE)") and a
    // name without a region tag are 60 Hz.
    bool isPalName(const std::string &name);
}

#endif //RETROPICO_REGION_H
