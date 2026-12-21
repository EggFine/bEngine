#include "Audio/MixerState.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#if defined(_M_X64) || defined(__SSE2__)
#include <xmmintrin.h>
#endif

// The callback's side of the mixer. Nothing here allocates, locks or waits.
namespace be::audio {
namespace {
constexpr float Pi = std::numbers::pi_v<float>;
constexpr float SpeedOfSound = 343, HeadRadius = .0875f;
constexpr float BlockSeconds = float(Mixer::Block) / Mixer::Rate;
constexpr float Quiet = 1e-4f; // -80 dB.
constexpr float Ceiling = .97f;

Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
Vec3 unit(Vec3 v, Vec3 otherwise) {
    const float n = std::sqrt(dot(v, v));
    return n > 1e-5f && std::isfinite(n) ? v * (1 / n) : otherwise;
}
float decibels(float db) { return std::pow(10.f, db / 20); }
// How far a value moves towards its target in one block.
float settle(float seconds) { return 1 - std::exp(-BlockSeconds / seconds); }
// Share of the input a one-pole filter takes per frame for a cutoff.
float opening(float hz) { return 1 - std::exp(-2 * Pi * std::min(hz, 23000.f) / Mixer::Rate); }

// Inverse distance, easing to exactly zero at `far`.
float falloff(float distance, const Play& p, float power) {
    const float near = std::max(p.near, .05f), far = std::max(p.far, near * 1.01f);
    if (distance >= far) return 0;
    const float edge = distance / far, window = 1 - edge * edge * edge * edge;
    return std::pow(near / std::max(distance, near), power) * window * window;
}
} // namespace

Voice* Mixer::Impl::find(Sound id) noexcept {
    for (auto& v : voices)
        if (v.id == id && id) return &v;
    return nullptr;
}

void Mixer::Impl::release(int file, int made) noexcept {
    if (file >= 0) slots[size_t(file)].state.store(FileSlot::Done, std::memory_order_release);
    if (made >= 0) clips[size_t(made)].busy.store(false, std::memory_order_release);
}

void Mixer::Impl::finish(Voice& v) noexcept {
    release(v.file, v.made);
    live[size_t(&v - voices.data())].store(0, std::memory_order_relaxed);
    v.id = 0;
    v.file = v.made = -1;
}

void Mixer::Impl::start(const Command& c) noexcept {
    Voice next;
    next.id = c.id;
    next.play = c.play;
    next.file = c.slot;
    next.made = c.made;
    next.wait = double(std::max(c.play.delay, 0.f)) * Rate;
    if (c.play.placed && c.play.travel) {
        const Vec3 d = c.play.position - ears.position;
        next.wait += double(std::sqrt(dot(d, d)) / SpeedOfSound) * Rate;
    }
    next.slope = c.play.fadeIn > 0 ? 1 / (c.play.fadeIn * Rate) : 0;
    next.level = c.play.fadeIn > 0 ? 0.f : 1.f;
    next.score = reach(next);
    // Every place taken: the least of them gives way, unless that is this one.
    auto& least = *std::ranges::min_element(voices, {}, [](const Voice& v) { return v.id ? v.score : -1e9f; });
    if (least.id && least.score >= next.score) {
        refused.fetch_add(1, std::memory_order_relaxed);
        release(c.slot, c.made);
    } else {
        if (least.id) finish(least);
        least = next;
        live[size_t(&least - voices.data())].store(c.id, std::memory_order_relaxed);
    }
    started.store(c.id, std::memory_order_release);
}

void Mixer::Impl::obey(const Command& c) noexcept {
    using enum Command::Kind;
    const auto leave = [&](Voice& v) {
        v.leaving = true;
        v.slope = -1 / (std::max(c.a, .002f) * Rate);
        if (v.wait > 0) finish(v); // Not heard yet.
    };
    switch (c.kind) {
    case Command::Kind::Play: start(c); break;
    case Stop: if (auto* v = find(c.id)) leave(*v); break;
    case StopAll:
        for (auto& v : voices)
            if (v.id) leave(v);
        break;
    case Move:
        if (auto* v = find(c.id)) {
            v->play.position = c.play.position;
            v->play.velocity = c.play.velocity;
        }
        break;
    case Occlude: if (auto* v = find(c.id)) v->play.occlusion = c.a; break;
    case Tune:
        if (auto* v = find(c.id)) {
            v->play.gain = c.a;
            v->play.pitch = c.b;
        }
        break;
    case Command::Kind::Listener:
        ears = c.listener;
        forward = unit(ears.forward, {0, 0, -1});
        right = unit(cross(forward, ears.up), {1, 0, 0});
        up = cross(right, forward);
        break;
    case Command::Kind::Room: enter(c.room, c.a); break;
    case Master: masterGain = c.a; break;
    case Volume: busGain[size_t(c.slot)] = c.a; break;
    case Mono: single = c.a > 0; break;
    }
}

// How much a sound matters right now: what is left of it at the listener.
float Mixer::Impl::reach(const Voice& v) const noexcept {
    float level = v.play.gain * busGain[size_t(v.play.bus)];
    if (v.play.placed) {
        const Vec3 d = v.play.position - ears.position;
        level *= falloff(std::sqrt(dot(d, d)), v.play, 1) * decibels(-11 * v.play.occlusion);
    }
    return level > Quiet ? level + 100.f * float(v.play.priority) : level;
}

// Only so many are computed. The rest keep their place in time, silently, and
// return when something louder ends: a generator does not stop for a gunfight.
void Mixer::Impl::choose() noexcept {
    std::array<Voice*, MaxPlaying> order;
    int count = 0, waiting = 0;
    for (auto& v : voices) {
        if (!v.id) continue;
        v.score = reach(v) * (v.heard ? 1.2f : 1.f); // Two equals should not take turns.
        v.heard = false;
        if (v.wait < Block && v.score > Quiet) order[size_t(count++)] = &v;
        else ++waiting;
    }
    const int most = std::min(count, MaxHeard);
    if (count > most)
        std::nth_element(order.begin(), order.begin() + most, order.begin() + count,
                         [](const Voice* a, const Voice* b) { return a->score > b->score; });
    for (int i = 0; i < most; ++i) order[size_t(i)]->heard = true;
    heard.store(most, std::memory_order_relaxed);
    playing.store(count + waiting, std::memory_order_relaxed);
}

// Works out what a sound should be at the end of this block.
void Mixer::Impl::sound(Voice& v) noexcept {
    const Play& p = v.play;
    if (v.wait >= Block) {
        v.wait -= Block;
        return;
    }
    Voice::Glide to;
    to.gain = v.heard ? p.gain * busGain[size_t(p.bus)] : 0;
    to.send = to.gain * p.reverb;
    to.step = p.pitch * (p.clip ? float(p.clip->rate) / Rate : 1.f);
    if (!p.placed) {
        to.send = 0;
    } else {
        const Vec3 away = p.position - ears.position;
        const float distance = std::sqrt(dot(away, away));
        const Vec3 way = distance > 1e-3f ? away * (1 / distance) : forward;
        // Inside half a metre a direction would flip with every small step.
        const float sure = std::min(1.f, distance / .5f);
        const float side = dot(way, right) * sure, ahead = dot(way, forward) * sure;
        const float muffle = std::clamp(p.occlusion, 0.f, 1.f);
        to.gain *= falloff(distance, p, 1) * decibels(-11 * muffle);
        to.send *= falloff(distance, p, .65f) * decibels(-7 * muffle);
        // Air takes the top away over hundreds of metres, a wall at once, and
        // the ear itself shades what comes from behind.
        float cutoff = 21000 / (1 + distance / 70) * std::exp(-3.7f * muffle);
        if (ahead < 0) cutoff *= 1 + .6f * ahead;
        to.dull = opening(cutoff);
        const float angle = std::asin(std::clamp(side, -1.f, 1.f));
        const float late = HeadRadius / SpeedOfSound * (angle + std::sin(angle)) * Rate;
        to.lag = {std::max(0.f, late), std::max(0.f, -late)};
        for (int e = 0; e < 2; ++e) {
            // Spherical head: the shadow is deepest at 150 degrees from the ear.
            const float from = std::acos(std::clamp(e ? side : -side, -1.f, 1.f));
            to.bright[size_t(e)] = 1.05f + .95f * std::cos(from / (150.f / 180 * Pi) * Pi);
        }
        const float closing = dot(ears.velocity - p.velocity, way);
        to.step *= std::clamp((SpeedOfSound + closing) / SpeedOfSound, .5f, 2.f);
    }
    if (v.fresh) {
        v.now = to;
        v.fresh = false;
    } else {
        // The game moves things sixty times a second. Easing over a few blocks
        // hides those steps.
        const float k = settle(.014f);
        const auto ease = [k](float a, float b) { return a + (b - a) * k; };
        to.gain = ease(v.now.gain, to.gain);
        to.send = ease(v.now.send, to.send);
        to.dull = ease(v.now.dull, to.dull);
        to.step = ease(v.now.step, to.step);
        for (size_t e = 0; e < 2; ++e) {
            to.lag[e] = ease(v.now.lag[e], to.lag[e]);
            to.bright[e] = ease(v.now.bright[e], to.bright[e]);
        }
    }
    if (v.file >= 0) read(v, to.gain, slots[size_t(v.file)].step * to.step);
    else sing(v, to);
    v.now = to;
}

// Mixes one block of a clip held in memory.
void Mixer::Impl::sing(Voice& v, const Voice::Glide& to) noexcept {
    const Play& p = v.play;
    const auto& from = v.now;
    const int16_t* data = p.clip->samples.data();
    const auto channels = int64_t(p.clip->channels), frames = int64_t(p.clip->frames());
    const int first = int(std::max(v.wait, 0.));
    v.wait = 0;
    const bool audible = std::max({from.gain, to.gain, from.send, to.send}) > Quiet * .1f;
    auto& out = bus[size_t(p.bus)];
    constexpr float Part = 1.f / Block, Scale = 1.f / 32768;
    const auto cell = [&](int64_t i, int64_t ch) -> float {
        if (i < 0 || i >= frames) {
            if (!p.loop) return 0;
            i = ((i % frames) + frames) % frames;
        }
        return data[i * channels + ch];
    };
    // Third-order interpolation between the four frames around a position.
    const auto sample = [&](double at, int64_t ch) {
        // Positions start a little below zero, where the far ear still waits.
        const auto i = int64_t(at + 64) - 64;
        const float f = float(at - double(i));
        float a, b, c, d;
        if (i >= 1 && i + 2 < frames) {
            const int16_t* s = data + (i - 1) * channels + ch;
            a = s[0], b = s[channels], c = s[2 * channels], d = s[3 * channels];
        } else {
            a = cell(i - 1, ch), b = cell(i, ch), c = cell(i + 1, ch), d = cell(i + 2, ch);
        }
        if (f == 0) return b * Scale;
        const float k1 = .5f * (c - a), k2 = a - 2.5f * b + 2 * c - .5f * d, k3 = .5f * (d - a) + 1.5f * (b - c);
        return (((k3 * f + k2) * f + k1) * f + b) * Scale;
    };
    for (int n = first; n < Block; ++n) {
        const float u = float(n + 1) * Part;
        if (v.slope != 0) {
            v.level += v.slope;
            if (v.level >= 1 && v.slope > 0) v.level = 1, v.slope = 0;
            if (v.level <= 0 && v.leaving) return finish(v);
        }
        if (audible) {
            const float gain = (from.gain + (to.gain - from.gain) * u) * v.level;
            if (!p.placed) {
                const float l = sample(v.at, 0);
                out[0][size_t(n)] += gain * l;
                out[1][size_t(n)] += gain * (channels == 2 ? sample(v.at, 1) : l);
            } else {
                const float dull = from.dull + (to.dull - from.dull) * u;
                const float send = (from.send + (to.send - from.send) * u) * v.level;
                constexpr float Shade = .1508f; // opening(1248), where the head begins to matter.
                for (size_t e = 0; e < 2; ++e) {
                    auto& ear = v.ear[e];
                    const float lag = from.lag[e] + (to.lag[e] - from.lag[e]) * u;
                    ear.first += dull * (sample(v.at - double(lag), 0) - ear.first);
                    ear.second += dull * (ear.first - ear.second);
                    ear.low += Shade * (ear.second - ear.low);
                    const float bright = from.bright[e] + (to.bright[e] - from.bright[e]) * u;
                    out[e][size_t(n)] += gain * (ear.low + bright * (ear.second - ear.low));
                    wet[size_t(n)] += .5f * send * ear.second;
                }
            }
        }
        v.at += double(from.step + (to.step - from.step) * u);
        if (v.at >= double(frames)) {
            if (!p.loop) return finish(v);
            v.at = std::fmod(v.at, double(frames));
        }
    }
}

// Mixes one block of a file that is being read ahead.
void Mixer::Impl::read(Voice& v, float gainTarget, float step) noexcept {
    auto& slot = slots[size_t(v.file)];
    auto& out = bus[size_t(v.play.bus)];
    const int first = int(std::max(v.wait, 0.));
    v.wait = 0;
    size_t at = slot.taken.load(std::memory_order_relaxed);
    const bool ended = slot.ended.load(std::memory_order_acquire); // Before `written`, which it completes.
    const size_t to = slot.written.load(std::memory_order_acquire);
    for (int n = first; n < Block; ++n) {
        if (v.slope != 0) {
            v.level += v.slope;
            if (v.level >= 1 && v.slope > 0) v.level = 1, v.slope = 0;
            if (v.level <= 0 && v.leaving) return finish(v);
        }
        if (at + 1 >= to) {
            if (ended) return finish(v);
            starved.fetch_add(1, std::memory_order_relaxed);
            break;
        }
        const float gain = (v.now.gain + (gainTarget - v.now.gain) * float(n + 1) / Block) * v.level, f = float(v.at);
        const float* a = &slot.ring[at % FileSlot::Ring * 2];
        const float* b = &slot.ring[(at + 1) % FileSlot::Ring * 2];
        out[0][size_t(n)] += gain * (a[0] + (b[0] - a[0]) * f);
        out[1][size_t(n)] += gain * (a[1] + (b[1] - a[1]) * f);
        v.at += double(step);
        const double whole = std::floor(v.at);
        at += size_t(whole);
        v.at -= whole;
    }
    slot.taken.store(std::min(at, to), std::memory_order_release);
}

// A change of room starts a second reverb and lets the first one ring out, so
// neither the size nor the colour of a tail ever jumps.
void Mixer::Impl::enter(const Room& room, float seconds) noexcept {
    if (spaces[size_t(place)].reverb.room() == room) {
        nextRoom.reset();
        return;
    }
    auto& other = spaces[size_t(1 - place)];
    if (other.out > 0) { // Still fading from the last change. Take this one after it.
        nextRoom = room;
        nextSeconds = seconds;
        return;
    }
    nextRoom.reset();
    const float step = BlockSeconds / std::max(seconds, .02f);
    auto& old = spaces[size_t(place)];
    old.inTarget = 0;
    old.inStep = step;
    old.outTarget = 0;
    old.outStep = step / 2.5f;
    other.reverb.set(room);
    other.in = 0;
    other.inTarget = 1;
    other.inStep = step;
    other.out = other.outTarget = 1;
    place = 1 - place;
}

void Mixer::Impl::reverberate() noexcept {
    for (auto& s : spaces) {
        if (s.out <= 0) continue;
        const auto toward = [](float a, float b, float step) { return a < b ? std::min(b, a + step) : std::max(b, a - step); };
        const float in = toward(s.in, s.inTarget, s.inStep), level = toward(s.out, s.outTarget, s.outStep);
        Channel feed, l{}, r{};
        for (size_t n = 0; n < Block; ++n) feed[n] = wet[n] * (s.in + (in - s.in) * float(n + 1) / Block);
        s.reverb.process(feed.data(), l.data(), r.data(), Block);
        for (size_t n = 0; n < Block; ++n) {
            const float g = s.out + (level - s.out) * float(n + 1) / Block;
            bus[size_t(Bus::Effects)][0][n] += g * l[n];
            bus[size_t(Bus::Effects)][1][n] += g * r[n];
        }
        s.in = in;
        s.out = level;
    }
    if (nextRoom && spaces[size_t(1 - place)].out <= 0) enter(Room(*nextRoom), nextSeconds);
}

void Mixer::Impl::block() noexcept {
    for (int most = 256; most > 0; --most) {
        const Command* c = queue.front();
        if (!c) break;
        obey(*c);
        queue.pop();
    }
    for (auto& b : bus) b = {};
    wet = {};
    choose();
    for (auto& v : voices)
        if (v.id) sound(v);
    reverberate();

    // Shots and speech push the background down for a moment. Footsteps stay
    // below the level at which that begins.
    float loud = 0;
    for (const Bus b : {Bus::Effects, Bus::Voice})
        for (const auto& ch : bus[size_t(b)])
            for (const float x : ch) loud = std::max(loud, std::abs(x));
    const float wanted = std::clamp((loud - .22f) / .5f, 0.f, 1.f);
    const float before = duck;
    duck += (wanted - duck) * settle(wanted > duck ? .02f : .7f);
    duckLevel.store(duck, std::memory_order_relaxed);
    const float gone = masterNow;
    masterNow += (masterGain - masterNow) * settle(.02f);
    mixed = {};
    for (size_t b = 0; b < size_t(BusCount); ++b) {
        const float depth = b == size_t(Bus::Ambience) ? -9.f : b == size_t(Bus::Music) ? -4.5f : 0.f;
        const float g0 = gone * decibels(depth * before), g1 = masterNow * decibels(depth * duck);
        for (size_t ch = 0; ch < 2; ++ch)
            for (size_t n = 0; n < Block; ++n)
                mixed[ch][n] += bus[b][ch][n] * (g0 + (g1 - g0) * float(n + 1) / Block);
    }
    if (single)
        for (size_t n = 0; n < Block; ++n) mixed[0][n] = mixed[1][n] = .5f * (mixed[0][n] + mixed[1][n]);

    // The limiter hears each block before handing out the one before it, so
    // the gain is already down when a peak arrives. Both ends of the ramp suit
    // the outgoing block, therefore nothing on the way exceeds the ceiling.
    float top = 0;
    for (auto& ch : mixed)
        for (float& x : ch) {
            if (!std::isfinite(x)) x = 0;
            top = std::max(top, std::abs(x));
        }
    if (top > peak.load(std::memory_order_relaxed)) peak.store(top, std::memory_order_relaxed);
    const float need = top > Ceiling ? Ceiling / top : 1.f;
    const float end = std::min({heldNeed, need, limit + (1 - limit) * settle(.15f)});
    for (size_t ch = 0; ch < 2; ++ch)
        for (size_t n = 0; n < Block; ++n) ready[ch][n] = held[ch][n] * (limit + (end - limit) * float(n + 1) / Block);
    held = mixed;
    limit = end;
    heldNeed = need;
    left = Block;
}

namespace {
// Fading filters end in denormal numbers, which are many times slower.
struct FlushDenormals {
#if defined(_M_X64) || defined(__SSE2__)
    unsigned before = _mm_getcsr();
    FlushDenormals() { _mm_setcsr(before | 0x8040); }
    ~FlushDenormals() { _mm_setcsr(before); }
#endif
};
} // namespace

void Mixer::render(float* stereo, int frames) noexcept {
    [[maybe_unused]] const FlushDenormals quick;
    auto& m = *impl_;
    // Whole blocks, whatever the device asks for: the result never depends on
    // the size of its buffer.
    while (frames > 0) {
        if (m.left == 0) m.block();
        const int n = std::min(frames, m.left), at = Block - m.left;
        for (int i = 0; i < n; ++i) {
            *stereo++ = m.ready[0][size_t(at + i)];
            *stereo++ = m.ready[1][size_t(at + i)];
        }
        m.left -= n;
        frames -= n;
    }
}

} // namespace be::audio
