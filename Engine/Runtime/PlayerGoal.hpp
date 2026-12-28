#pragma once
#include "Runtime/PlayerControl.hpp"

namespace be::play {
enum class Objective { Approach, Enter, Collect };
struct GoalReport {
    Id target{};
    unsigned ticks{};
    std::string failure;
    explicit operator bool() const { return failure.empty(); }
};
// A navigator may read the town map, but can only affect play by issuing
// ordinary player input. The host advances one tick and commits any new
// collision before accepting the next input.
GoalReport pursue(PlayerControl&, Town&, Objective, Id target, unsigned budget,
                  const std::function<PlayerFrame(Controls)>& advance);
} // namespace be::play
