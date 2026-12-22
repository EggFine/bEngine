#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace be::audio {

struct Vec3 {
    float x = 0, y = 0, z = 0;
};

// What lies in one direction from the listener, as a ray found it.
struct Facing {
    Vec3 way;            // Unit vector in the world.
    float distance = 0;  // Metres to the first surface. Zero: open as far as the ray went.
    float absorb = .06f; // Share of the sound it keeps. Tile .02, plaster .05, wood .1, grass .4, curtains .5.
    float bright = 7000; // Hz above which it scatters more than it reflects.
};

// All that shapes an echo. There is no list of rooms: a field, an alley, a hall
// and the doorway between two of them differ only in what the rays found.
struct Surroundings {
    static constexpr int Most = 20;
    std::array<Facing, Most> around;
    int count = 0;
};

// A set of directions that serves most places: level all round, two rings
// slanting up, straight up and straight down. A few a frame are enough.
inline constexpr int Feelers = 17;
Vec3 feeler(int index);

// The dense part of an echo, after a few bounces.
struct Tail {
    float decay = .1f;   // Seconds for it to fall by 60 dB.
    float size = 20;     // Metres to a typical surface.
    float bright = 4000; // Hz where it dies twice as fast.
    float level = 0;     // Against the same sound heard from one metre. Zero with nothing around.
};
// Sabine and Eyring's reasoning with what the rays saw: the share of directions
// that are open or soft says how much is lost per bounce, and the distances how
// often it bounces.
Tail tail(const Surroundings&);

// The first bounce off every surface, separately: each from its own direction,
// as late as the way there and back takes.
class Echoes final {
public:
    explicit Echoes(float rate);
    // Glides to a new place. Does not allocate.
    void set(const Surroundings&) noexcept;
    // Adds frames, at most 256 at a time, heard by a head facing `ahead`.
    void process(const float* in, float* left, float* right, int frames, Vec3 ahead, Vec3 toRight) noexcept;
    static constexpr float Farthest = 170; // Metres.

private:
    struct Tap {
        Vec3 way;
        float wantDelay = 0, wantGain = 0, wantOpen = 1; // Frames, level, share a filter lets through.
        float delay = 0, gain = 0, open = 1;
        std::array<float, 2> pan{}, lag{}, low{};
        bool fresh = true;
    };
    float rate_;
    std::array<Tap, Surroundings::Most> taps_;
    std::vector<float> history_; // Power of two.
    size_t cursor_ = 0;
    std::array<std::array<float, 256>, 2> blur_{};
    std::array<size_t, 2> blurAt_{};
};

} // namespace be::audio
