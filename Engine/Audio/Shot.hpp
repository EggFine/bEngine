#pragma once

#include "Audio/Clip.hpp"

namespace be::audio {

// A firearm heard close by, with nothing around it: the shock at the muzzle,
// the gas behind it and the working of the action. What the place adds comes
// from the surroundings of the listener.
struct Shot {
    float power = 1;     // Powder against a 9 mm pistol. A rifle about 3, a shotgun about 4.
    float barrel = .1f;  // Metres. A longer one is less sharp.
    bool action = true;  // Slide, case and trigger. Off when only the muzzle is heard, far away.
    uint32_t seed = 1;
};
// Decibels at one metre.
float loudness(const Shot&);
// One mono clip at 48 kHz with its peak near full scale.
Clip render(const Shot&);

} // namespace be::audio
