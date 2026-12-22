#pragma once

#include "Audio/Clip.hpp"

#include <array>
#include <cstdint>
#include <stop_token>
#include <vector>

namespace be::audio {

// A plucked instrument: how its strings vibrate and what the wood adds. Every
// partial of the string is worked out from the wave equation with stiffness
// and losses, in the two planes a string swings in.
struct Strings {
    float stiff = 6e-5f;   // How far the upper partials are out of tune with the lowest.
    float damp = 1.2f;     // Loss per second at 220 Hz.
    float loss = 1.2e-6f;  // Loss that grows with the square of the pitch.
    float spot = .19f;     // Where it is plucked, as a share of its length.
    float soft = 2800;     // Hz a fingertip still lets through. A plectrum about 5000.
    float nail = .035f;    // The click of the nail.
    struct Wood { float hz = 0, ring = .02f, gain = 0; };
    std::array<Wood, 6> body;
};
namespace strings {
inline constexpr Strings Guitar{6e-5f, 1.2f, 1.2e-6f, .19f, 2800, .035f,
    {{{98, .040f, 1}, {196, .028f, .9f}, {272, .016f, .5f}, {390, .012f, .6f}, {545, .009f, .5f}, {760, .006f, .4f}}}};
inline constexpr Strings Qin{3e-5f, .72f, .8e-6f, .13f, 2700, .05f,
    {{{82, .045f, .9f}, {163, .030f, .8f}, {236, .020f, .7f}, {410, .012f, .5f}, {620, .008f, .4f}, {}}}};
inline constexpr Strings Pipa{9e-5f, 2.6f, .75e-6f, .09f, 5200, .11f,
    {{{230, .012f, .5f}, {460, .010f, 1}, {680, .008f, .9f}, {930, .006f, .7f}, {1500, .004f, .4f}, {}}}};
} // namespace strings

struct Note {
    float at = 0;       // Seconds into the passage.
    float key = 57;     // Counted in semitones, 69 being 440 Hz. May lie between two.
    float force = .5f;
    const Strings* on = &strings::Qin;
    float seconds = 6;  // It has died away by then.
    float until = 0;    // Seconds after which a finger damps it, such as when the next one is played. 0 lets it ring.
    float hush = .16f;  // How fast that is.
    float rise = 0;     // Semitones it is slid up from.
    float drop = 0, dropFrom = 1.1f, dropOver = .8f; // Semitones it is slid down by, from when and how slowly.
    float shake = 0;    // Vibrato in cents.
    float mute = 0;     // The hand on the strings: 0 free to 1 a dull thud.
    float pan = 0;      // -1 left to 1 right.
    bool harmonic = false; // Touched, not pressed: only every other partial sounds.
};
// A blow on something without a tone of its own.
struct Beat {
    enum class On : uint8_t { Drum, Bamboo };
    float at = 0, force = .5f;
    On on = On::Drum;
    float pitch = 57; // Hz of the drum's skin.
    float pan = 0;
};
// A few bars with their own room around them, ready to be played as one clip.
struct Passage {
    std::vector<Note> notes;
    std::vector<Beat> beats;
    float seconds = 20;  // The end is faded, so leave time for the last note.
    float room = 3;      // Seconds the room rings.
    float depth = 9;     // Metres to its walls.
    float wet = .5f;     // How much of the room is heard.
    float gain = 1;
    uint32_t seed = 1;   // Of all that differs from one playing to the next.
};
// Takes a few milliseconds a note, so call it away from the frame. Gives an
// empty clip when asked to stop. Levels are kept: a quiet passage stays quiet.
Clip render(const Passage&, std::stop_token = {});

} // namespace be::audio
