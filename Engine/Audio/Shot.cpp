#include "Audio/Shot.hpp"
#include "Audio/Synthesis.hpp"

#include <array>

namespace be::audio {
using namespace synthesis;

float loudness(const Shot& s) { return 157 + 9 * std::log10(std::max(s.power, .05f)) - 12 * std::max(0.f, s.barrel - .1f); }

Clip render(const Shot& s) {
    Random r(s.seed);
    const float power = std::clamp(s.power, .1f, 10.f), longer = std::cbrt(power) * r.between(.96f, 1.05f);
    const float sharp = 1 / (1 + 1.2f * std::max(0.f, s.barrel - .1f));
    Track out(size_t(.13f * longer * Rate));
    // The shock: up at once, down through zero, back within a millisecond.
    const float first = .0004f * longer;
    for (size_t i = 0; i < out.size() && float(i) / Rate < first * 7; ++i) {
        const float t = float(i) / Rate / first;
        out[i] += (1 - t) * std::exp(-1.1f * t);
    }
    // The gas tears the air. Each part is lower and later than the one before,
    // and none has a pitch.
    lay(out, breath(r, 900, 15000 * sharp, .00006f, .0016f * longer, sharp), .00002f);
    lay(out, breath(r, 240, 5200, .0003f, .0052f * longer, .85f), .0002f);
    lay(out, breath(r, 70, 800, .0012f, .0085f * longer, .75f), .0008f);
    lay(out, breath(r, 1000, 6500, .004f, .012f * longer, .07f), .002f);
    // One smooth shove that follows and is over.
    const float width = .0028f * longer, middle = .0060f * longer;
    for (size_t i = 0; i < out.size() && float(i) / Rate < middle + 5 * width; ++i) {
        const float t = (float(i) / Rate - middle) / width;
        out[i] -= .5f * 1.6487f * t * std::exp(-.5f * t * t);
    }
    // Air this loud no longer moves in proportion.
    constexpr float Drive = 1.7f;
    for (float& v : out) v = std::tanh(v * Drive);
    if (s.action) {
        struct Knock { float at, level, hz; };
        for (const Knock k : {Knock{.016f, .030f, 2100}, {.047f, .05f, 1700}, {.0515f, .03f, 2600}}) {
            Track hit = breath(r, 1800, 9000, .0001f, .0015f, .9f);
            hit.resize(size_t(.03f * Rate));
            for (const auto& [ratio, decay, level] : {std::array{1.f, .0022f, 1.f}, {1.57f, .0018f, .8f}, {2.31f, .0014f, .6f}, {3.2f, .001f, .5f}}) {
                const float turn = 2 * Pi * k.hz * ratio * r.between(.98f, 1.02f) / Rate;
                for (size_t i = 0; i < hit.size(); ++i) hit[i] += .6f * level * std::sin(turn * float(i)) * std::exp(-float(i) / Rate / decay);
            }
            lay(out, hit, k.at * r.between(.95f, 1.06f), k.level);
        }
    }
    return finish(out);
}

} // namespace be::audio
