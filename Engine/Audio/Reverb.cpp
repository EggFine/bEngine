#include "Audio/Reverb.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>

namespace be::audio {
namespace {
constexpr float SpeedOfSound = 343;
constexpr float MaxLine = .22f, MaxTap = .6f; // Seconds.
// Spacing without common factors keeps the tail from ringing on one note.
constexpr std::array<float, 8> LineRatio{.613f, .727f, .859f, 1.f, 1.171f, 1.363f, 1.549f, 1.787f};
// Path lengths of the first reflections, as multiples of the room size.
constexpr std::array<std::array<float, 7>, 2> TapPath{{{1.23f, 2.11f, 2.87f, 3.94f, 5.21f, 6.63f, 8.37f},
                                                       {1.57f, 1.92f, 3.31f, 3.62f, 5.77f, 6.18f, 8.94f}}};
constexpr std::array<float, 7> TapSign{1, -1, 1, 1, -1, 1, -1};
constexpr float Diffusion = .6f;

float lowpass(float hz, float rate) {
    return 1 - std::exp(-2 * std::numbers::pi_v<float> * std::min(hz, rate * .45f) / rate);
}
} // namespace

Reverb::Reverb(float rate) : rate_(rate) {
    for (auto& line : lines_) line.buffer.resize(size_t(MaxLine * rate) + 8);
    for (auto& d : diffusers_) d.buffer.resize(size_t(.03f * rate) + 8);
    history_.resize(std::bit_ceil(size_t(MaxTap * rate) + 1));
    set(rooms::Outdoors);
}

void Reverb::set(const Room& room) {
    room_ = room;
    const float size = std::clamp(room.size, 1.f, 60.f), decay = std::clamp(room.decay, .05f, 12.f);
    const float turn = std::max(.009f, size * 1.8f / SpeedOfSound); // Between two walls.
    const float wave = 2 * std::numbers::pi_v<float> * std::min(room.bright, rate_ * .45f) / rate_;
    for (int i = 0; i < Lines; ++i) {
        auto& line = lines_[size_t(i)];
        line.length = std::clamp(int(turn * LineRatio[size_t(i)] * rate_) | 1, 8, int(line.buffer.size()));
        line.gain = std::pow(10.f, -3 * float(line.length) / (decay * rate_));
        // A one-pole filter that loses, at `bright`, as much again per pass as
        // the gain does, so that frequency decays in half the time.
        const float g = line.gain * line.gain, b = 1 - g * std::cos(wave);
        line.damp = g < .9999f ? (b - std::sqrt(std::max(0.f, b * b - (1 - g) * (1 - g)))) / (1 - g) : 0;
        line.at = 0;
        line.low = 0;
        std::ranges::fill(line.buffer, 0.f);
    }
    for (int i = 0; i < 2; ++i) {
        auto& d = diffusers_[size_t(i)];
        d.length = std::clamp(int(turn * (i ? .137f : .211f) * rate_) | 1, 16, int(d.buffer.size()));
        d.at = 0;
        std::ranges::fill(d.buffer, 0.f);
    }
    for (int t = 0; t < Taps; ++t) {
        for (size_t ear = 0; ear < 2; ++ear)
            tapAt_[ear][size_t(t)] =
                std::clamp(int(size * TapPath[ear][size_t(t)] / SpeedOfSound * rate_), 1, int(history_.size()) - 1);
        tapGain_[size_t(t)] = TapSign[size_t(t)] * std::pow(.72f, float(t));
    }
    tapDamp_ = lowpass(room.bright * 1.6f, rate_);
    tapLow_ = {};
    std::ranges::fill(history_, 0.f);
    cursor_ = 0;
}

void Reverb::process(const float* in, float* left, float* right, int frames) {
    const size_t mask = history_.size() - 1;
    for (int n = 0; n < frames; ++n) {
        history_[cursor_] = in[n];
        float near[2]{};
        for (size_t ear = 0; ear < 2; ++ear) {
            for (size_t t = 0; t < Taps; ++t)
                near[ear] += tapGain_[t] * history_[(cursor_ - size_t(tapAt_[ear][t])) & mask];
            tapLow_[ear] += tapDamp_ * (near[ear] - tapLow_[ear]);
        }
        cursor_ = (cursor_ + 1) & mask;

        float x = in[n];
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
        left[n] += room_.early * tapLow_[0] + room_.late * (out[0] - out[1] + out[2] + out[3] - out[4] - out[5]);
        right[n] += room_.early * tapLow_[1] + room_.late * (out[2] + out[3] - out[4] + out[5] + out[6] - out[7]);
    }
}

} // namespace be::audio
