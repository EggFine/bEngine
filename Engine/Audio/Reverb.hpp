#pragma once

#include <array>
#include <vector>

namespace be::audio {

// What a place does to sound. The game decides where the listener is.
struct Room {
    float decay = 1;      // Seconds for the tail to fall by 60 dB.
    float size = 8;       // Metres to a typical wall.
    float bright = 5000;  // Hz where the tail dies twice as fast. Soft walls are low.
    float early = .5f;    // Level of the first separate reflections.
    float late = .3f;     // Level of the tail.
    bool operator==(const Room&) const = default;
};

namespace rooms {
inline constexpr Room Outdoors{.decay = .9f, .size = 26, .bright = 1800, .early = .10f, .late = .05f};
inline constexpr Room Street{.decay = 1.5f, .size = 11, .bright = 2600, .early = .38f, .late = .13f};
inline constexpr Room SmallRoom{.decay = .45f, .size = 2.4f, .bright = 4200, .early = .55f, .late = .26f};
inline constexpr Room Stairwell{.decay = 1.9f, .size = 3.2f, .bright = 3800, .early = .55f, .late = .42f};
inline constexpr Room Hall{.decay = 2.6f, .size = 13, .bright = 3400, .early = .34f, .late = .34f};
inline constexpr Room Tunnel{.decay = 3.4f, .size = 5, .bright = 2200, .early = .5f, .late = .5f};
} // namespace rooms

// Mono in, stereo out: a handful of separate reflections, then eight delay
// lines feeding each other. Allocates only when constructed. The caller should
// flush denormal numbers, in which every tail ends.
class Reverb final {
public:
    explicit Reverb(float rate);
    void set(const Room&); // Also forgets what is still ringing.
    const Room& room() const { return room_; }
    // Adds frames of reverberation to the two outputs.
    void process(const float* in, float* left, float* right, int frames);

private:
    static constexpr int Lines = 8, Taps = 7;
    struct Line {
        std::vector<float> buffer;
        int length = 1, at = 0;
        float gain = 0, damp = 0, low = 0;
    };
    struct Diffuser {
        std::vector<float> buffer;
        int length = 1, at = 0;
    };
    float rate_;
    Room room_;
    std::array<Line, Lines> lines_;
    std::array<Diffuser, 2> diffusers_;
    std::vector<float> history_; // Power of two.
    size_t cursor_ = 0;
    std::array<std::array<int, Taps>, 2> tapAt_{};
    std::array<float, Taps> tapGain_{};
    float tapDamp_ = 0;
    std::array<float, 2> tapLow_{};
};

} // namespace be::audio
