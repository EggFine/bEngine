#include "Audio/Music.hpp"
#include "Audio/Reverb.hpp"
#include "Audio/Synthesis.hpp"

namespace be::audio {
using namespace synthesis;
namespace {
// Strings have next to nothing above what this carries.
constexpr float Slow = 24000;
constexpr int Piece = 32; // Samples between two looks at the pitch.

float hertz(float key) { return 440 * std::exp2((key - 69) / 12); }
float ease(float u) {
    u = std::clamp(u, 0.f, 1.f);
    return u * u * (3 - 2 * u);
}
// The shared noise burst counts in samples of the full rate.
Track tick(Random& r, float low, float high, float attack, float decay, float level) {
    constexpr float Half = Slow / Rate;
    return breath(r, low / Half, high / Half, attack * Half, decay * Half, level);
}
void add(Track& out, const Track& x, float at) {
    const auto first = size_t(std::max(at, 0.f) * Slow);
    for (size_t i = 0; i < x.size() && first + i < out.size(); ++i) out[first + i] += x[i];
}
void normalize(Track& x) {
    float most = 1e-9f;
    for (const float v : x) most = std::max(most, std::abs(v));
    for (float& v : x) v /= most;
}

Track pluck(const Note& n, Random& r) {
    const Strings& s = *n.on;
    Track out(size_t(std::clamp(n.seconds, .1f, 12.f) * Slow));
    const float root = hertz(n.key), spot = s.spot * r.between(.88f, 1.12f), pace = r.between(4.2f, 5.f), sway = r.between(0, 2 * Pi);
    // Where the pitch is at every look, against the written one.
    std::vector<float> bend(out.size() / Piece + 1);
    float turn = sway;
    for (size_t i = 0; i < bend.size(); ++i) {
        const float t = float(i * Piece) / Slow;
        const float grow = std::clamp((t - .3f) / .5f, 0.f, 1.f) * std::exp(-std::max(0.f, t - .9f) / 1.1f);
        turn += 2 * Pi * pace * Piece / Slow;
        float cents = 5.5f * n.force * std::exp(-t / .07f) + n.shake * grow * std::sin(turn); // A string just let go is tighter.
        if (n.rise > 0) cents -= 100 * n.rise * (1 - ease((t - .07f) / .17f));
        if (n.drop > 0) cents -= 100 * n.drop * ease((t - n.dropFrom) / std::max(n.dropOver, .05f));
        bend[i] = std::exp2(cents / 1200);
    }
    const int top = int(std::min(64.f, Slow * .45f / root));
    for (int k = 1; k <= top; ++k) {
        if (n.harmonic && k % 2) continue;
        const float stretch = float(k) * std::sqrt(1 + s.stiff * float(k * k)), hz = root * stretch;
        float gain = std::abs(std::sin(float(k) * Pi * spot)) / float(k) * std::exp(-hz / (s.soft * (1 + 1.5f * n.force)));
        if (n.harmonic) gain *= 2 * std::exp(-hz / 1500);
        if (gain < 2e-5f || hz > Slow * .46f) continue;
        const float rate = s.damp * std::pow(root / 220, .35f) + s.loss * hz * hz + n.mute * (6 + hz * .012f);
        // Across the top the string loses its swing fast, along it slowly.
        const float planes[2][3]{{1, rate, 1}, {.42f, rate * .42f, 1 + r.between(2e-4f, 7e-4f)}};
        for (const auto& [share, fade, beside] : planes) {
            const float keep = std::exp(-fade / Slow);
            float x = 0, y = gain * share; // A point going round, ever closer to the middle.
            const size_t end = std::min(out.size(), size_t(8.5f / fade * Slow) + 1);
            for (size_t i = 0; i < end; i += Piece) {
                const float w = 2 * Pi * hz * beside * bend[i / Piece] / Slow, c = std::cos(w) * keep, z = std::sin(w) * keep;
                for (size_t j = i; j < std::min(i + Piece, end); ++j) {
                    const float a = x * c + y * z;
                    y = y * c - x * z, x = a;
                    out[j] += x;
                }
            }
        }
    }
    normalize(out);
    add(out, n.harmonic ? tick(r, 500, 2500, .0005f, .004f, s.nail * (.5f + n.force)) : tick(r, 1300, 7000, .0002f, .0025f, s.nail * (.5f + n.force)), 0);
    if (n.rise > 0 || n.drop > 0) { // The finger rubs along the winding.
        float low = 0, high = 0;
        for (size_t i = 0; i < out.size(); ++i) {
            const size_t k = i / Piece;
            const float moved = k + 1 < bend.size() ? std::abs(bend[k + 1] - bend[k]) * 17.3f * Slow / Piece : 0; // Semitones a second.
            high += .6f * (r.noise() - high), low += .2f * (high - low);
            out[i] += (high - low) * std::min(moved, 20.f) * .0016f;
        }
    }
    const size_t last = std::min(out.size() / 4, size_t(2 * Slow));
    for (size_t i = 0; i < out.size(); ++i) {
        const float t = float(i) / Slow;
        float g = n.force * std::min(1.f, t / .0007f);
        if (n.until > 0 && t > n.until) g *= .04f + .96f * std::exp(-(t - n.until) / std::max(n.hush, .005f));
        if (const size_t left = out.size() - 1 - i; left < last) g *= ease(float(left) / float(last));
        out[i] *= g;
    }
    return out;
}
Track strike(const Beat& b, Random& r) {
    Track out(size_t((b.on == Beat::On::Drum ? 1.2f : .15f) * Slow));
    if (b.on == Beat::On::Drum) {
        // A round skin. A hard blow stretches it, so the tone starts high and sinks.
        constexpr float modes[][2]{{1, 1}, {1.59f, .55f}, {2.14f, .35f}, {2.3f, .28f}, {2.65f, .22f}, {2.92f, .18f}, {3.5f, .12f}};
        for (const auto& [ratio, gain] : modes) {
            const float hz = b.pitch * ratio * r.between(.99f, 1.01f), fade = 3.6f + 2.6f * ratio;
            float phase = 0;
            for (size_t i = 0; i < out.size(); ++i) {
                const float t = float(i) / Slow;
                phase += 2 * Pi * hz * (1 + .22f * b.force * std::exp(-t / .035f)) / Slow;
                out[i] += gain * std::sin(phase) * std::exp(-t * fade);
            }
        }
        normalize(out);
        add(out, tick(r, 220, 1500, .0004f, .010f, .30f * b.force), 0);
    } else {
        constexpr float modes[][3]{{1080, .016f, 1}, {1730, .010f, .7f}, {2650, .007f, .5f}, {3900, .004f, .3f}};
        for (const auto& [hz, ring, gain] : modes) {
            const float w = 2 * Pi * hz * r.between(.98f, 1.02f) / Slow;
            for (size_t i = 0; i < out.size(); ++i) out[i] += gain * std::sin(w * float(i)) * std::exp(-float(i) / Slow / ring);
        }
        normalize(out);
    }
    const size_t last = std::min(out.size(), size_t(.1f * Slow));
    for (size_t i = 0; i < out.size(); ++i)
        out[i] *= b.force * std::min(1.f, float(i) / Slow / .0012f) * std::min(1.f, float(out.size() - 1 - i) / float(last));
    return out;
}
// The wood under the strings answers at a few pitches of its own.
void resound(Track& x, const Strings& s) {
    Track wood(x.size());
    for (const auto& w : s.body) {
        if (w.gain <= 0) continue;
        const float r = std::exp(-1 / (w.ring * Slow)), turn = 2 * Pi * w.hz / Slow;
        const float a = 2.4f * w.gain / (w.ring * Slow) * r * std::sin(turn), b = 2 * r * std::cos(turn), c = -r * r;
        float before = 0, y1 = 0, y2 = 0;
        for (size_t i = 0; i < x.size(); ++i) {
            const float y = a * before + b * y1 + c * y2;
            before = x[i], y2 = y1, y1 = y;
            wood[i] += y;
        }
    }
    for (size_t i = 0; i < x.size(); ++i) x[i] += wood[i];
}
} // namespace

Clip render(const Passage& p, std::stop_token stop) {
    Random r(p.seed);
    const auto length = size_t(std::clamp(p.seconds, .5f, 60.f) * Slow);
    Track left(length), right(length), sent(length);
    const auto place = [&](const Track& x, float pan) {
        const float side = std::clamp(pan, -1.f, 1.f) * .72f, l = std::sqrt(1 - side), q = std::sqrt(1 + side);
        const auto late = size_t(std::abs(pan) * .0003f * Slow); // The far ear hears it later.
        for (size_t i = 0; i < length; ++i) {
            const float far = i >= late ? x[i - late] : 0;
            left[i] += l * (pan > 0 ? far : x[i]), right[i] += q * (pan < 0 ? far : x[i]);
            sent[i] += x[i];
        }
    };
    // Everything on one instrument goes through its wood together.
    std::vector<const Strings*> used;
    for (const auto& n : p.notes)
        if (std::ranges::find(used, n.on) == used.end()) used.push_back(n.on);
    for (const auto* s : used) {
        std::vector<float> pans;
        for (const auto& n : p.notes)
            if (n.on == s && std::ranges::find(pans, n.pan) == pans.end()) pans.push_back(n.pan);
        for (const float pan : pans) {
            Track track(length);
            for (const auto& n : p.notes) {
                if (n.on != s || n.pan != pan) continue;
                if (stop.stop_requested()) return {};
                add(track, pluck(n, r), n.at);
            }
            resound(track, *s);
            place(track, pan);
        }
    }
    for (const auto& b : p.beats) {
        if (stop.stop_requested()) return {};
        Track track(length);
        add(track, strike(b, r), b.at);
        place(track, b.pan);
    }
    if (p.wet > 0) {
        Reverb hall(Slow);
        hall.set({.decay = p.room, .size = p.depth, .bright = 2600, .level = p.wet});
        hall.process(sent.data(), left.data(), right.data(), int(length));
    }
    Clip clip;
    clip.channels = 2, clip.rate = uint32_t(Slow);
    clip.samples.resize(length * 2);
    const size_t last = std::min(length, size_t(1.5f * Slow));
    for (size_t i = 0; i < length; ++i) {
        const float g = .36f * p.gain * ease(float(length - 1 - i) / float(last));
        const auto put = [&](float v) {
            v *= g;
            const float a = std::abs(v); // Bent only where it gets loud.
            if (a > .55f) v = std::copysign(.55f + .37f * std::tanh((a - .55f) / .37f), v);
            return int16_t(std::lround(v * 32000));
        };
        clip.samples[2 * i] = put(left[i]), clip.samples[2 * i + 1] = put(right[i]);
    }
    return clip;
}

} // namespace be::audio
