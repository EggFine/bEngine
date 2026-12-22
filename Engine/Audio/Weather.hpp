#pragma once

#include "Audio/Impact.hpp"
#include "Audio/Mixer.hpp"

#include <array>
#include <atomic>

namespace be::audio {

// The weather, and how much of it finds its way to the listener.
struct Sky {
    float rain = 0;       // 0 to 1, a cloudburst.
    float wind = 0;       // Metres per second.
    float cover = 0;      // Share of the sky overhead that something keeps the rain off, 0 to 1.
    const Material* roof = &materials::Concrete; // What that is made of.
    float roofHeight = 3; // Metres above the ears.
    float open = 1;       // Share of all directions through which the weather is heard, 0 to 1.
    float side = 0;       // Where those lie: -1 all to the left, 1 all to the right.
    // Shares of the ground that the drops fall on nearby. What is left is soft.
    float hard = 1, water = 0;
    float leaves = .2f;   // Trees and tall grass nearby, 0 to 1.
};

// Rain and wind worked out from the state of the sky, drop by drop near the
// listener and as a bed of noise beyond. There is no recording and no loop.
class Weather final : public Generator {
public:
    explicit Weather(uint32_t seed = 1);
    // From any one thread, as often as wanted. Changes take about a third of a second.
    void set(const Sky&);
    void render(float* left, float* right, int frames) noexcept override;

private:
    // What `set` works out and the callback glides to.
    enum Value { Bed, BedTop, BedLow, Near, NearTone, NearDecay, Wet, Roof, RoofTone, RoofDecay, RoofLevel, Drip,
                 Low, LowTop, Middle, Leaves, Draft, Side, Values };
    std::array<std::atomic<float>, Values> want_{};
    std::array<float, Values> now_{};
    bool fresh_ = true;

    // A drop: a few random samples through one damped resonance.
    struct Drop {
        float a = 0, b = 0, y1 = 0, y2 = 0, left = 0, right = 0, push = 0;
        int pushes = 0, life = 0;
    };
    void fall(float hz, float decay, float level, float side) noexcept;
    static constexpr int Drops = 72;
    std::array<Drop, Drops> drops_;
    int next_ = 0;
    uint32_t random_;
    float unit() noexcept;
    float bell() noexcept;

    struct Channel {
        float a = 0, b = 0, c = 0, d = 0;      // Rain.
        float e = 0, f = 0, g = 0;             // Low wind.
        float h = 0, i = 0;                    // Air.
        float j = 0, k = 0, l = 0;             // Leaves.
    };
    std::array<Channel, 2> channel_;
    // Gusts: a slow walk for the whole wind and a quicker one for each side.
    struct Walk {
        float at = 0, slow = 0, goal = 0, left = 0;
    };
    std::array<Walk, 4> walks_;
    void wander(Walk&, float seconds, float pace) noexcept;
    float draft1_ = 0, draft2_ = 0;
};

} // namespace be::audio
