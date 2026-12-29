#include "Audio/Reverb.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace be::audio {
namespace {
constexpr float SpeedOfSound = 343;
constexpr float MaxLine = .22f; // Seconds.
// Spacing without common factors keeps the tail from ringing on one note.
constexpr std::array<float, 8> LineRatio{.613f, .727f, .859f, 1.f, 1.171f, 1.363f, 1.549f, 1.787f};
constexpr std::array<float, 4> DiffuserRatio{.211f, .137f, .083f, .317f};
constexpr float Diffusion = .6f;
constexpr float Boom = 140; // Hz. Below this, walls, doors and windows give way.
} // namespace

Reverb::Reverb(float rate) : rate_(rate) {
    for (auto& line : lines_) line.buffer.resize(size_t(MaxLine * rate) + 8);
    for (auto& d : diffusers_) d.buffer.resize(size_t(.03f * rate) + 8);
    set({});
}

void Reverb::set(const Tail& tail) noexcept {
    size_ = std::clamp(tail.size, .5f, 60.f);
    // Between two walls. Lines shorter than this would leave so few notes that
    // a small room rings like a pipe. What comes earlier is the echoes' part.
    const float turn = std::max(.021f, size_ * 1.6f / SpeedOfSound);
    for (int i = 0; i < Lines; ++i) {
        auto& line = lines_[size_t(i)];
        line.length = std::clamp(int(turn * LineRatio[size_t(i)] * rate_) | 1, 8, int(line.buffer.size()));
        line.at = 0;
        line.low = 0;
        std::fill_n(line.buffer.begin(), line.length, 0.f);
    }
    for (size_t i = 0; i < diffusers_.size(); ++i) {
        auto& d = diffusers_[i];
        d.length = std::clamp(int(turn * DiffuserRatio[i] * rate_) | 1, 16, int(d.buffer.size()));
        d.at = 0;
        std::fill_n(d.buffer.begin(), d.length, 0.f);
    }
    low_ = 0;
    coefficients(tail); // Line lengths changed even if the tail controls did not.
    for (auto& line : lines_) line.gain = line.wantGain, line.damp = line.wantDamp;
    level_ = wantLevel_;
}

void Reverb::follow(const Tail& tail) noexcept {
    if (tail.decay != target_.decay || tail.bright != target_.bright || tail.level != target_.level)
        coefficients(tail);
}

void Reverb::coefficients(const Tail& tail) noexcept {
    target_ = tail;
    const float decay = std::clamp(tail.decay, .02f, 12.f);
    const float wave = 2 * std::numbers::pi_v<float> * std::min(tail.bright, rate_ * .45f) / rate_;
    const float cosine = std::cos(wave);
    float energy = 0;
    for (auto& line : lines_) {
        line.wantGain = std::pow(10.f, -3 * float(line.length) / (decay * rate_));
        // A one-pole filter that loses, at `bright`, as much again per pass as
        // the gain does, so that frequency decays in half the time.
        const float g = line.wantGain * line.wantGain, b = 1 - g * cosine;
        line.wantDamp = g < .9999f ? (b - std::sqrt(std::max(0.f, b * b - (1 - g) * (1 - g)))) / (1 - g) : 0;
        energy += g / Lines;
    }
    // What one unit of sound becomes over all passes, so `level` means the same
    // for a short tail and a long one. Six of the eight lines reach each ear.
    wantLevel_ = tail.level / std::sqrt(1.5f * energy / std::max(1 - energy, 1e-4f) + 1e-6f);
}

void Reverb::process(const float* in, float* left, float* right, int frames) noexcept {
    const float ease = 1 - std::exp(-float(frames) / (.05f * rate_));
    for (auto& line : lines_) {
        line.gain += (line.wantGain - line.gain) * ease;
        line.damp += (line.wantDamp - line.damp) * ease;
    }
    const float deep = 1 - std::exp(-2 * std::numbers::pi_v<float> * Boom / rate_);
    const float before = level_, step = (wantLevel_ - level_) * ease / float(frames);
    level_ += (wantLevel_ - level_) * ease;
    for (int n = 0; n < frames; ++n) {
        low_ += deep * (in[n] - low_);
        float x = in[n] - low_;
        for (auto& d : diffusers_) {
            float& cell = d.buffer[size_t(d.at)];
            const float held = cell;
            cell = x + Diffusion * held;
            x = held - Diffusion * cell;
            if (++d.at >= d.length) d.at = 0;
        }
        float out[Lines], sum = 0;
        for (size_t i = 0; i < Lines; ++i) {
            auto& line = lines_[i];
            line.low = line.buffer[size_t(line.at)] * (1 - line.damp) + line.low * line.damp;
            out[i] = line.low * line.gain;
            sum += out[i];
        }
        // Every line hears all the others: a mirror across the diagonal keeps
        // the energy and mixes quickly.
        const float shared = sum * (2.f / Lines);
        for (size_t i = 0; i < Lines; ++i) {
            auto& line = lines_[i];
            line.buffer[size_t(line.at)] = x * (i & 1 ? -.5f : .5f) + out[i] - shared;
            if (++line.at >= line.length) line.at = 0;
        }
        const float level = before + step * float(n + 1);
        left[n] += level * (out[0] - out[1] + out[2] + out[3] - out[4] - out[5]);
        right[n] += level * (out[2] + out[3] - out[4] + out[5] + out[6] - out[7]);
    }
}

} // namespace be::audio
