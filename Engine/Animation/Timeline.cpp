#include "Animation/Timeline.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace be::animation {
namespace {
float checked(float t) {
    if (!std::isfinite(t) || t < 0) throw std::invalid_argument("Invalid timeline duration");
    return t;
}
} // namespace
float ease(Ease kind, float t) {
    t = std::clamp(t, 0.f, 1.f);
    const float u = 1 - t;
    switch (kind) {
    case Ease::Smooth: return t * t * (3 - 2 * t);
    case Ease::InQuad: return t * t;
    case Ease::OutQuad: return 1 - u * u;
    case Ease::OutCubic: return 1 - u * u * u;
    case Ease::OutBack: return 1 + u * u * (1.70158f - 2.70158f * u);
    default: return t;
    }
}
Timeline& Timeline::wait(float seconds) {
    end_ = checked(end_ + checked(seconds));
    return *this;
}
Timeline& Timeline::tween(Key id, float from, float to, float seconds, Ease kind) {
    const float end = checked(end_ + checked(seconds));
    tracks_.push_back({id, from, to, end_, end, kind});
    end_ = end;
    return *this;
}
Timeline& Timeline::merge(const Timeline& other, float offset) {
    if (this == &other) return merge(Timeline(other), offset);
    end_ = std::max(end_, checked(offset + other.end_));
    for (auto t : other.tracks_) {
        t.start += offset;
        t.end += offset;
        tracks_.push_back(t);
    }
    for (auto m : other.markers_) {
        m.time += offset;
        markers_.push_back(m);
    }
    return *this;
}
Timeline& Timeline::parallel(const Timeline& other) {
    return merge(other, 0);
}
Timeline& Timeline::then(const Timeline& other) {
    return merge(other, end_);
}
Timeline& Timeline::at(float seconds, Key id) {
    markers_.push_back({checked(seconds), id, false});
    end_ = std::max(end_, seconds);
    return *this;
}
Timeline& Timeline::cue(Key id) {
    return at(end_, id);
}
Timeline& Timeline::waitForInput() {
    markers_.push_back({end_, 0, true});
    return *this;
}
float Timeline::sample(Key id, float seconds, float fallback) const {
    const Track* active = nullptr;
    for (const auto& track : tracks_)
        if (track.id == id && seconds >= track.start && (!active || active->start <= track.start))
            active = &track;
    if (!active) return fallback;
    if (seconds >= active->end) return active->to;
    return std::lerp(active->from, active->to,
                     ease(active->curve, (seconds - active->start) / (active->end - active->start)));
}
void Player::play(Timeline clip) {
    clip_ = std::move(clip);
    std::ranges::stable_sort(clip_.markers_, {}, &Timeline::Marker::time);
    time_ = 0;
    next_ = 0;
    paused_ = waiting_ = false;
    events.clear();
}
void Player::speed(float multiplier) {
    speed_ = checked(multiplier);
}
void Player::seek(float seconds) {
    time_ = std::min(checked(seconds), duration());
    next_ = size_t(std::ranges::upper_bound(clip_.markers_, time_, {}, &Timeline::Marker::time) -
                   clip_.markers_.begin());
    waiting_ = false;
    events.clear();
}
void Player::resume() {
    waiting_ = paused_ = false;
}
void Player::skip() {
    seek(duration());
}
void Player::advance(float seconds) {
    checked(seconds);
    if (waiting_ || paused_ || speed_ == 0) return;
    const float target = std::min(time_ + seconds * speed_, duration());
    while (next_ < clip_.markers_.size() && clip_.markers_[next_].time <= target) {
        const auto& m = clip_.markers_[next_++];
        if (m.gate) {
            waiting_ = true;
            time_ = m.time;
            return;
        }
        events.emit({m.id, m.time});
    }
    time_ = target;
}
} // namespace be::animation
