#pragma once
#include "UI/Controls.hpp"
#include <array>
#include <span>
#include <vector>

namespace be::ui {
inline Grid flow(Grid::Cell b, int count, float minimum, float gap, int limit) {
    if (count < 1 || minimum <= 0 || gap < 0 || b.w <= 0 || b.h <= 0 || limit < 1) return {};
    const int cols = std::clamp(int((b.w + gap) / (minimum + gap)), 1, std::min(limit, count));
    const int rows = 1 + (count - 1) / cols;
    if (gap * (rows - 1) >= b.h) return {};
    return {b.x, b.y, b.w, b.h, gap, cols, rows};
}
inline int fontSize(int base, float scale, int maxHeight) {
    if (!std::isfinite(scale) || scale <= 0) scale = 1;
    return int(std::round(std::clamp(float(base) * scale, 1.f, float(std::max(1, maxHeight)))));
}
// Four non-overlapping quads. Can be drawn with any renderer.
inline std::array<Grid::Cell, 4> spotlight(Grid::Cell area, Grid::Cell hole) {
    if (area.w <= 0 || area.h <= 0) return {};
    const float right = area.x + area.w, bottom = area.y + area.h;
    const float x = std::clamp(hole.x, area.x, right), y = std::clamp(hole.y, area.y, bottom);
    const float x2 = std::clamp(hole.x + hole.w, x, right), y2 = std::clamp(hole.y + hole.h, y, bottom);
    return {{{area.x, area.y, area.w, y - area.y},
             {area.x, y2, area.w, bottom - y2},
             {area.x, y, x - area.x, y2 - y},
             {x2, y, right - x2, y2 - y}}};
}
struct GuideStep {
    int target;
    float duration; // Zero waits indefinitely for a matching action.
};
class Guide {
    std::vector<GuideStep> steps_;
    size_t index_{};
    float elapsed_{};
    bool paused_{};

  public:
    void start(std::span<const GuideStep> steps) {
        steps_.assign(steps.begin(), steps.end());
        index_ = 0;
        elapsed_ = 0;
        paused_ = false;
    }
    bool done() const { return index_ >= steps_.size(); }
    size_t index() const { return index_; }
    int target() const { return done() ? -1 : steps_[index_].target; }
    void pause(bool value) { paused_ = value; }
    bool paused() const { return paused_; }
    float fraction() const {
        return !done() && steps_[index_].duration > 0 ? std::min(1.f, elapsed_ / steps_[index_].duration) : 0;
    }
    bool accept(int id) {
        if (done() || id != target()) return false;
        ++index_;
        elapsed_ = 0;
        return true;
    }
    // Report one due action at most. The application confirms it after execution.
    bool advance(float dt) {
        if (paused_ || done() || !std::isfinite(dt) || dt < 0) return false;
        const auto duration = steps_[index_].duration;
        if (!(duration > 0)) return false;
        elapsed_ = std::min(duration, elapsed_ + dt);
        return elapsed_ >= duration;
    }
};
} // namespace be::ui
