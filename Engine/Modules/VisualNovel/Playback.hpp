#pragma once

#include "Modules/VisualNovel/Story.hpp"
#include "Core/Utf8.hpp"
#include <algorithm>
#include <cmath>

namespace be::vn {

enum class Mode { Manual, Auto, Skip };

struct Timing {
    float charactersPerSecond = 23;
    float minimumWait = 1.25f;
    float secondsPerCharacter = .075f;
    float skipInterval = .12f;
};

// An optional dialogue clock. Call enter after each page change and suspend
// tick while a menu is covering the text. No wall clock or audio API required.
class Playback {
public:
    explicit Playback(Timing timing = {}) : timing_(timing) {
        if (!(timing.charactersPerSecond > 0) || timing.minimumWait < 0 ||
            timing.secondsPerCharacter < 0 || timing.skipInterval < 0)
            throw std::invalid_argument("Invalid dialogue timing");
    }

    void enter(const Page& page, bool restored = false) {
        count_ = utf8::count(page.text);
        canAdvance_ = !page.next.empty() && page.turn.empty();
        elapsed_ = 0;
        visible_ = restored || mode_ == Mode::Skip ? float(count_) : 0.f;
        if (restored || !canAdvance_) pause();
    }
    Mode mode() const { return mode_; }
    size_t visible() const { return size_t(visible_); }
    bool revealed() const { return visible() >= count_; }
    float secondsSinceReveal() const { return elapsed_; }
    void reveal() { visible_ = float(count_); }
    void pause() { mode_ = Mode::Manual; }

    void toggle(Mode requested) {
        if (!canAdvance_) { reveal(); return; }
        mode_ = mode_ == requested ? Mode::Manual : requested;
        elapsed_ = 0;
        if (mode_ == Mode::Skip) reveal();
    }

    // True requests a normal advance. Choices always require explicit input.
    // Text speed never scales the hold after the last glyph or the skip interval.
    bool tick(float seconds, bool voicePlaying = false, float textRate = 1.f, float autoRate = 1.f) {
        if (!std::isfinite(seconds) || seconds < 0) throw std::invalid_argument("Invalid time step");
        if (!std::isfinite(textRate) || textRate < 0 || !std::isfinite(autoRate) || autoRate <= 0)
            throw std::invalid_argument("Invalid playback rate");
        if (!revealed()) {
            if (textRate == 0) reveal();
            else visible_ = std::min(float(count_), visible_ + seconds * timing_.charactersPerSecond * textRate);
            return false;
        }
        elapsed_ += seconds;
        return (mode_ == Mode::Auto && !voicePlaying &&
                elapsed_ * autoRate >= timing_.minimumWait + float(count_) * timing_.secondsPerCharacter) ||
               (mode_ == Mode::Skip && elapsed_ >= timing_.skipInterval);
    }

private:
    Timing timing_;
    Mode mode_ = Mode::Manual;
    size_t count_{};
    float elapsed_{}, visible_{};
    bool canAdvance_{};
};

} // namespace be::vn
