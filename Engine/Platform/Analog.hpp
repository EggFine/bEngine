#pragma once

#include <algorithm>
#include <cmath>

namespace be {
inline float axisResponse(float value, float deadzone) {
    const float dead = std::clamp(deadzone, 0.f, .99f);
    const float magnitude = std::clamp((std::abs(value) - dead) / (1.f - dead), 0.f, 1.f);
    return std::copysign(magnitude, value);
}

// Scale both components by the same factor to preserve the direction.
inline float stickScale(float x, float y, float deadzone) {
    const float length = std::sqrt(x*x + y*y);
    return length > 0 ? axisResponse(length, deadzone) / length : 0.f;
}
} // namespace be
