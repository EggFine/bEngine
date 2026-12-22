#pragma once

#include "Audio/Clip.hpp"

namespace be::audio {

// A sound from a throat without words: a moan, a gasp, a growl, a roar. Two
// folds that open and close, breath torn by them, and a mouth that moves while
// it sounds. All of it is computed, so no two are the same.
struct Voice {
    float seconds = 2;
    float pitch = 80;  // Hz at the start.
    float rise = 3;    // Semitones up to the middle of it; negative to fall.
    float fall = 4;    // Semitones down from there to the end.
    float force = .5f; // 0 barely pressed out, 1 a roar.
    float breath = .4f; // Air next to the tone: 0 clear, 1.5 a gasp.
    float rough = .6f; // Uneven folds: 0 a healthy voice, 1 torn.
    float wet = .2f;   // Fluid in the throat.
    float size = 1;    // Length of the throat and mouth against a grown man's. A child has .72.
    float mouth[3]{0, .5f, .2f}; // Open at the start, the middle and the end: 0 closed to a hum, 1 wide.
    uint32_t seed = 1;
};

// Sound pressure level in dB, one metre away.
float loudness(const Voice&);

Clip render(const Voice&);

} // namespace be::audio
