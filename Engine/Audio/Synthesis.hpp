#pragma once

// Private to the library: the few tools every computed sound is built with.
#include "Audio/Clip.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace be::audio::synthesis {
inline constexpr float Rate = 48000, Pi = std::numbers::pi_v<float>;

struct Random {
    uint32_t state;
    explicit Random(uint32_t seed) : state(seed * 2654435761u ^ 0x9E3779B9u) {
        if (!state) state = 1;
        for (int i = 0; i < 4; ++i) next();
    }
    uint32_t next() {
        state ^= state << 13, state ^= state >> 17, state ^= state << 5;
        return state;
    }
    float unit() { return float(next() >> 8) / float(1 << 24); }
    float noise() { return 2 * unit() - 1; }
    float between(float a, float b) { return a + (b - a) * unit(); }
    float bell() { return (noise() + noise() + noise()) * .98f; } // Close to a normal spread of one.
};

using Track = std::vector<float>;

// Share of the input a one-pole filter takes per sample for a cutoff.
inline float opening(float hz) { return 1 - std::exp(-2 * Pi * std::min(hz, 20000.f) / Rate); }

// Noise between two pitches under a swell, with its peak at `level`.
inline Track breath(Random& r, float low, float high, float attack, float decay, float level) {
    Track x(size_t((attack * 3 + decay * 7) * Rate) + 8);
    const float up = opening(high), down = opening(low);
    const float rise = std::exp(-1 / (std::max(attack, 1e-5f) * Rate)), fall = std::exp(-1 / (decay * Rate));
    float a = 0, b = 0, c = 0, d = 0, quiet = 1, loud = 1, most = 1e-9f;
    for (float& v : x) {
        a += up * (r.noise() - a);
        b += up * (a - b);
        c += down * (b - c);
        d += down * (b - c - d);
        quiet *= rise, loud *= fall;
        v = (b - c - d) * (1 - quiet) * loud;
        most = std::max(most, std::abs(v));
    }
    for (float& v : x) v *= level / most;
    return x;
}

inline void lay(Track& out, const Track& x, float start, float gain = 1) {
    const auto first = size_t(std::max(start, 0.f) * Rate);
    for (size_t i = 0; i < x.size() && first + i < out.size(); ++i) out[first + i] += gain * x[i];
}

// Takes out what only pushes the loudspeaker to one side, lets the end die
// away and brings the peak near full scale.
inline Clip finish(Track& out) {
    const float slow = 1 - std::exp(-2 * Pi * 18 / Rate);
    float offset = 0, most = 1e-9f;
    for (float& v : out) {
        offset += slow * (v - offset);
        v -= offset;
    }
    const size_t end = std::min(out.size() / 6, size_t(.03f * Rate));
    for (size_t i = 0; i < end; ++i) out[out.size() - 1 - i] *= float(i) / float(end);
    for (const float v : out) most = std::max(most, std::abs(v));
    Clip clip;
    clip.samples.reserve(out.size());
    for (const float v : out) clip.samples.push_back(int16_t(std::lround(v / most * 29000)));
    return clip;
}

} // namespace be::audio::synthesis
