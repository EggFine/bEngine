#pragma once

#include "Audio/Surroundings.hpp"

#include <array>
#include <vector>

namespace be::audio {

// Mono in, stereo out: eight delay lines feeding each other. Allocates only
// when constructed. The caller should flush denormal numbers, in which every
// tail ends.
class Reverb final {
public:
    explicit Reverb(float rate);
    void set(const Tail&) noexcept; // Also forgets what is still ringing.
    // Takes on decay, colour and level at once and without a step. The size,
    // which cannot change while it rings, stays.
    void follow(const Tail&) noexcept;
    float size() const { return size_; }
    // Adds frames of reverberation to the two outputs.
    void process(const float* in, float* left, float* right, int frames) noexcept;

private:
    static constexpr int Lines = 8;
    struct Line {
        std::vector<float> buffer;
        int length = 1, at = 0;
        float gain = 0, damp = 0, low = 0;
        float wantGain = 0, wantDamp = 0;
    };
    struct Diffuser {
        std::vector<float> buffer;
        int length = 1, at = 0;
    };
    void coefficients(const Tail&) noexcept;
    Tail target_;
    float rate_, size_ = 20, level_ = 0, wantLevel_ = 0, low_ = 0;
    std::array<Line, Lines> lines_;
    std::array<Diffuser, 4> diffusers_;
};

} // namespace be::audio
