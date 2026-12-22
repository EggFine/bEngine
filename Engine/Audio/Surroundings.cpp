#include "Audio/Surroundings.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>

namespace be::audio {
namespace {
constexpr float SpeedOfSound = 343, HeadRadius = .0875f;
// How much a wall sends straight back. The rest goes astray over its windows,
// pipes and edges, and arrives as part of the tail.
constexpr float Straight = .75f;
// Echoes fade a little slower with distance here than in the open air. The
// loudest sounds are turned down to spare the ears, and their echoes are not.
constexpr float Spread = .8f;

float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
bool hit(const Facing& f) { return f.distance > 0 && f.distance < Echoes::Farthest; }
} // namespace

Vec3 feeler(int i) {
    const auto toward = [](float turn, float up) {
        const float a = turn * 2 * std::numbers::pi_v<float>, level = std::sqrt(1 - up * up);
        return Vec3{std::sin(a) * level, up, -std::cos(a) * level};
    };
    if (i < 8) return toward(float(i) / 8, .02f);
    if (i < 12) return toward((float(i) + .5f) / 4, .5f);
    if (i < 15) return toward((float(i) + .25f) / 3, .84f);
    return {0, i == 15 ? 1.f : -1.f, 0};
}

Tail tail(const Surroundings& s) {
    float kept = 0, distance = 0, bright = 0;
    int hits = 0;
    for (int i = 0; i < s.count; ++i) {
        const Facing& f = s.around[size_t(i)];
        if (!hit(f)) continue;
        ++hits;
        kept += std::clamp(f.absorb, 0.f, 1.f);
        // One near wall should not make a hall small, nor one far wall an alley wide.
        distance += std::log(std::max(f.distance, .3f));
        bright += std::log(std::clamp(f.bright, 200.f, 20000.f));
    }
    Tail t;
    if (hits == 0) return t;
    const float n = float(hits);
    const float lost = std::clamp((float(s.count - hits) + kept) / float(s.count), .015f, .98f);
    t.size = std::exp(distance / n);
    // A sphere of radius r is crossed in 4r/3 on average. Air keeps a little too.
    const float crossing = 1.33f * t.size, perMetre = -std::log(1 - lost) / crossing + .0006f;
    t.decay = std::clamp(13.8f / (SpeedOfSound * perMetre), .02f, 8.f);
    t.bright = std::clamp(std::exp(bright / n) * .62f / (1 + t.size / 60), 700.f, 9000.f);
    // The first bounce is computed on its own, so only what is left after two counts.
    const float left = 1 - lost, power = 4 * left * left / (t.size * t.size * lost);
    const float level = std::sqrt(power);
    // Bare walls ring more than anyone wants to hear for hours.
    t.level = .45f * level / (1 + .15f * level);
    return t;
}

Echoes::Echoes(float rate) : rate_(rate) {
    history_.resize(std::bit_ceil(size_t(2 * Farthest / SpeedOfSound * rate) + 1024));
}

void Echoes::set(const Surroundings& s) noexcept {
    for (int i = 0; i < Surroundings::Most; ++i) {
        Tap& t = taps_[size_t(i)];
        const Facing& f = s.around[size_t(i)];
        if (i >= s.count || !hit(f)) {
            t.wantGain = 0;
            continue;
        }
        // A wall answers from where it is squarely met. Beside that point the
        // same wall is farther away and sends little back. And what has nothing
        // of its own distance next to it is a post or a corner, not a wall.
        bool square = true;
        int beside = 0, wide = 0;
        for (int j = 0; j < s.count; ++j) {
            const Facing& o = s.around[size_t(j)];
            const float near = j == i ? 0.f : dot(o.way, f.way);
            if (near < .6f) continue;
            ++beside;
            if (!hit(o)) continue;
            if (o.distance < f.distance * .97f) square = false;
            wide += o.distance * near < 1.5f * f.distance;
        }
        const float extent = beside ? .3f + .7f * float(wide) / float(beside) : 1.f;
        const float path = 2 * f.distance;
        t.way = f.way;
        t.wantDelay = path / SpeedOfSound * rate_;
        t.wantGain = Straight * (square ? 1.f : .3f) * extent * std::sqrt(1 - std::clamp(f.absorb, 0.f, 1.f)) /
                     std::pow(std::max(path, 1.5f), Spread);
        const float hz = std::clamp(f.bright / (1 + path / 150), 200.f, rate_ * .45f);
        t.wantOpen = 1 - std::exp(-2 * std::numbers::pi_v<float> * hz / rate_);
    }
}

void Echoes::process(const float* in, float* left, float* right, int frames, Vec3 ahead, Vec3 toRight) noexcept {
    // A wall is not a mirror: two short all-pass filters smear every echo over
    // a few milliseconds without colouring it.
    constexpr std::array<size_t, 2> Length{61, 149};
    constexpr float Smear = .45f;
    const size_t mask = history_.size() - 1, start = cursor_;
    for (int n = 0; n < frames; ++n) {
        float x = in[n];
        for (size_t b = 0; b < 2; ++b) {
            float& cell = blur_[b][blurAt_[b]];
            const float held = cell;
            cell = x + Smear * held;
            x = held - Smear * cell;
            if (++blurAt_[b] >= Length[b]) blurAt_[b] = 0;
        }
        history_[(start + size_t(n)) & mask] = x;
    }
    cursor_ = (start + size_t(frames)) & mask;

    const float part = 1 / float(frames), ease = 1 - std::exp(-float(frames) / (.012f * rate_));
    const std::array<float*, 2> out{left, right};
    for (Tap& t : taps_) {
        if (t.gain == 0 && t.wantGain == 0) continue;
        // A wall that comes nearer slides. A different wall takes over in silence.
        const bool other = std::abs(t.wantDelay - t.delay) > 60 + .08f * t.delay;
        if (other && t.gain < 1e-5f) {
            t.delay = t.wantDelay;
            t.open = t.wantOpen;
            t.low = {};
            t.fresh = true;
        }
        const bool settled = std::abs(t.wantDelay - t.delay) <= 60 + .08f * t.delay;
        float gain = t.gain + ((settled ? t.wantGain : 0.f) - t.gain) * ease;
        if (gain < 1e-5f && (t.wantGain == 0 || !settled)) gain = 0;
        const float most = .04f * float(frames);
        const float delay = t.delay + (settled ? std::clamp((t.wantDelay - t.delay) * ease, -most, most) : 0.f);
        t.open += (t.wantOpen - t.open) * ease;
        const float side = std::clamp(dot(t.way, toRight), -1.f, 1.f), front = dot(t.way, ahead);
        const float late = HeadRadius / SpeedOfSound * (std::asin(side) + side) * rate_;
        for (size_t e = 0; e < 2; ++e) {
            const float facing = e ? side : -side;
            const float pan = .74f + .26f * facing - (front < 0 ? -.10f * front : 0.f), lag = std::max(0.f, e ? -late : late);
            if (t.fresh) t.pan[e] = pan, t.lag[e] = lag;
            const float nextPan = t.pan[e] + (pan - t.pan[e]) * ease, nextLag = t.lag[e] + (lag - t.lag[e]) * ease;
            const float g0 = t.gain * t.pan[e], g1 = gain * nextPan;
            const float d0 = t.delay + t.lag[e], d1 = delay + nextLag;
            float low = t.low[e];
            for (int n = 0; n < frames; ++n) {
                const float u = float(n + 1) * part;
                // Behind the newest sample by at least two, so both neighbours exist.
                const float back = std::max(d0 + (d1 - d0) * u, 2.f), whole = std::floor(back), f = back - whole;
                const size_t at = start + size_t(n) + history_.size() - size_t(whole);
                const float x = history_[at & mask] * (1 - f) + history_[(at - 1) & mask] * f;
                low += t.open * (x - low);
                out[e][n] += (g0 + (g1 - g0) * u) * low;
            }
            t.low[e] = low;
            t.pan[e] = nextPan;
            t.lag[e] = nextLag;
        }
        t.fresh = false;
        t.gain = gain;
        t.delay = delay;
    }
}

} // namespace be::audio
