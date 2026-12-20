#pragma once

#include <algorithm>
#include <cmath>

namespace be::ui {
inline bool contains(float x, float y, float w, float h, float px, float py) {
    return px >= x && py >= y && px < x + w && py < y + h;
}

// Range [first, end) can exclude non-selectable entries such as autosave.
inline int wrapFocus(int current, int delta, int first, int end) {
    const int count = end - first;
    return count > 0 ? first + ((current - first + delta) % count + count) % count : first;
}

inline int sliderValue(float fraction, int minimum, int maximum, int step) {
    if (step <= 0 || maximum <= minimum || !std::isfinite(fraction)) return minimum;
    const auto steps = std::lround(std::clamp(fraction, 0.f, 1.f) * (maximum - minimum) / step);
    return std::clamp(minimum + int(steps) * step, minimum, maximum);
}

inline float countdown(float seconds, float dt) { return std::max(0.f, seconds - dt); }
} // namespace be::ui
