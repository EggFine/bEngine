#include "Audio/Voice.hpp"
#include "Audio/Synthesis.hpp"

#include <array>

namespace be::audio {
using namespace synthesis;
namespace {
// Nothing in a throat reaches higher than this carries.
constexpr float Slow = 24000;

struct Formant { float hz, width, gain; };
constexpr std::array<std::array<Formant, 4>, 3> Mouths{{
    {{{340, 90, 1}, {790, 130, .40f}, {2200, 260, .10f}, {3100, 350, .06f}}},
    {{{480, 110, 1}, {1080, 150, .55f}, {2350, 260, .22f}, {3300, 350, .12f}}},
    {{{690, 140, 1}, {1180, 170, .60f}, {2500, 280, .20f}, {3500, 400, .10f}}},
}};
// A resonance whose pitch can move while it sounds.
struct Resonance {
    float a = 0, b = 0, c = 0, y1 = 0, y2 = 0;
    void tune(float hz, float width, float gain) {
        const float r = std::exp(-Pi * width / Slow);
        b = 2 * r * std::cos(2 * Pi * hz / Slow), c = -r * r;
        a = gain * (1 - r) * std::sqrt(1 - 2 * r * std::cos(4 * Pi * hz / Slow) + r * r);
    }
    float operator()(float x) {
        const float y = a * x + b * y1 + c * y2;
        y2 = y1, y1 = y;
        return y;
    }
};
// Wanders around zero, now here and now there, about once in `period`.
struct Drift {
    float from = 0, to = 0, at = 1;
    float operator()(Random& r, float step, float period) {
        if ((at += step / period) >= 1) from = to, to = r.bell() * .8f, at = 0;
        const float s = at * at * (3 - 2 * at);
        return from + (to - from) * s;
    }
};
float arc(float u, const float (&m)[3]) { return u < .5f ? m[0] + (m[1] - m[0]) * u * 2 : m[1] + (m[2] - m[1]) * (u * 2 - 1); }
} // namespace

float loudness(const Voice& v) { return 58 + 34 * std::clamp(v.force, 0.f, 1.f) - 4 * std::min(v.breath, 1.5f); }

Clip render(const Voice& v) {
    Random r(v.seed);
    const float seconds = std::clamp(v.seconds, .15f, 8.f), force = std::clamp(v.force, 0.f, 1.f), rough = std::clamp(v.rough, 0.f, 1.f);
    const float size = std::clamp(v.size, .4f, 2.f), peak = r.between(.32f, .55f);
    Track out(size_t(seconds * Slow));
    std::array<float, 4> apart;
    for (float& a : apart) a = r.between(.95f, 1.05f) / size;

    constexpr int Piece = 24; // The mouth moves a thousand times a second.
    std::array<Resonance, 4> mouth;
    Resonance chest, bubble;
    Drift slow, quick, tear, mood;
    chest.tune(150 / size, 170, .55f);
    float phase = 1, open = 0, closing = 0, blow = 1, air = 0, deep = 0, before = 0, bubbleLeft = 0, bubbleHz = 500, pop = 0;
    bool weak = false;
    for (size_t i = 0; i < out.size(); i += Piece) {
        const float u = float(i) / float(out.size()), step = Piece / Slow;
        const float bent = u < peak ? v.rise * std::sin(Pi / 2 * u / peak) : v.rise - (v.rise + v.fall) * std::pow((u - peak) / (1 - peak), 1.4f);
        const float shake = .30f * slow(r, step, .11f) + (.25f + .8f * rough) * quick(r, step, .024f);
        const float hz = v.pitch * std::exp2((bent + shake) / 12);
        const float swell = std::sin(Pi * std::pow(u, .6f)), press = std::pow(std::max(swell, 0.f), .8f) * (.9f + .25f * mood(r, step, .28f));
        const float torn = rough * std::clamp(.55f + .5f * tear(r, step, .3f), 0.f, 1.f);
        const float wide = std::clamp(arc(u, v.mouth), 0.f, 1.f) * 2;
        const int low = std::min(int(wide), 1);
        for (size_t k = 0; k < 4; ++k) {
            const Formant &a = Mouths[size_t(low)][k], &b = Mouths[size_t(low) + 1][k];
            const float t = wide - float(low);
            // Pressed harder, the folds shut faster and the upper part gains.
            mouth[k].tune((a.hz + (b.hz - a.hz) * t) * apart[k], a.width + (b.width - a.width) * t,
                          (a.gain + (b.gain - a.gain) * t) * (k > 1 ? .45f + 4.5f * force * force : k ? .85f + .9f * force * force : 1.f));
        }
        const float opened = .0052f - .0022f * force; // Seconds from open to shut.
        for (size_t n = i; n < std::min(i + Piece, out.size()); ++n) {
            phase += hz / Slow;
            if (phase >= 1) {
                phase -= std::floor(phase);
                // The false folds join in and hold back every other push, which
                // sounds an octave lower.
                weak = !weak;
                blow = std::exp((.08f + .24f * rough) * r.bell()) * (weak ? 1 - .75f * torn : 1);
                open = 0;
            }
            // Air through the folds rises slowly and is cut off at once.
            open += 1 / Slow;
            const float t = open / opened, flow = t < 1 ? std::sin(Pi * t) * std::sin(Pi * t) * t * blow : 0;
            const float push = (flow - before) * 9;
            before = flow;
            air += .55f * (r.noise() - air);
            deep += .07f * (air - deep);
            const float rush = (air - deep) * (v.breath + .5f * force * force) * (.35f + .65f * (t < 1 ? 1.f : .4f)) * .5f;
            // Bubbles that rise and burst, one after another.
            if ((bubbleLeft -= 1 / Slow) <= 0) {
                bubbleLeft = r.between(.008f, .055f), bubbleHz = r.between(240, 900), pop = v.wet * r.between(.2f, 1.f);
                bubble.tune(bubbleHz, 90, 1);
            }
            const float gurgle = bubble(pop * (r.unit() < .2f ? r.noise() : 0)) * 6;
            pop *= .995f;
            const float source = (push + rush) * press;
            float x = 0;
            for (auto& m : mouth) x += m(source);
            x += chest(source) + gurgle * press;
            closing += .5f * (x - closing);
            out[n] = closing;
        }
    }
    // Swallowed at both ends rather than cut, and pressed against its limit.
    float most = 1e-9f;
    for (const float x : out) most = std::max(most, std::abs(x));
    const float drive = (1.2f + 1.8f * force) / most;
    const size_t in = size_t(std::min(.08f, seconds * .1f) * Slow), away = size_t(std::min(.30f, seconds * .2f) * Slow);
    for (size_t i = 0; i < out.size(); ++i) {
        const float edge = std::min({1.f, float(i) / float(in), float(out.size() - 1 - i) / float(away)});
        out[i] = std::tanh(out[i] * drive) * std::sin(edge * Pi / 2);
    }
    Clip clip = finish(out);
    clip.rate = uint32_t(Slow);
    return clip;
}

} // namespace be::audio
