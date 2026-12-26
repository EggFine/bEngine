#pragma once

#include "Core/Events.hpp"
#include <vector>
#include <cstddef>
#include <cstdint>

namespace be::animation {
using Key = std::uint32_t;
enum class Ease { Linear, Smooth, InQuad, OutQuad, OutCubic, OutBack };
float ease(Ease, float fraction);

class Player;
// Clips are value objects. A Player owns its copy, so editing the original
// cannot invalidate a running timeline.
class Timeline {
  public:
    Timeline& wait(float seconds);
    Timeline& tween(Key channel, float from, float to, float seconds, Ease curve = Ease::Linear);
    Timeline& parallel(const Timeline& other); // Both start at zero. End at the longer duration.
    Timeline& then(const Timeline& other);
    Timeline& cue(Key event);
    Timeline& at(float seconds, Key event);
    Timeline& waitForInput();
    [[nodiscard]] float duration() const { return end_; }
    [[nodiscard]] float sample(Key channel, float seconds, float fallback = 0) const;

  private:
    friend class Player;
    struct Track {
        Key id;
        float from, to, start, end;
        Ease curve;
    };
    struct Marker {
        float time;
        Key id;
        bool gate;
    };
    float end_{};
    std::vector<Track> tracks_;
    std::vector<Marker> markers_;
    Timeline& merge(const Timeline&, float offset);
};

struct Cue {
    Key id;
    float time;
};
class Player {
  public:
    void play(Timeline);
    void pause(bool paused = true) { paused_ = paused; }
    void speed(float multiplier);
    void advance(float seconds);
    // Seeking is silent and consumes markers up to and including the destination.
    void seek(float seconds);
    void resume();
    void skip();
    [[nodiscard]] float time() const { return time_; }
    [[nodiscard]] float duration() const { return clip_.duration(); }
    [[nodiscard]] bool waiting() const { return waiting_; }
    [[nodiscard]] bool done() const { return !waiting_ && time_ >= duration() && next_ == clip_.markers_.size(); }
    [[nodiscard]] float value(Key channel, float fallback = 0) const {
        return clip_.sample(channel, time_, fallback);
    }
    Events<Cue> events;

  private:
    Timeline clip_;
    float time_{}, speed_ = 1;
    size_t next_{};
    bool paused_{}, waiting_{};
};
} // namespace be::animation
