#pragma once

#include "Modules/Building/Building.hpp"

namespace be::building {

// Where a camera that follows a person keeps, room by room, so it need not
// jump about between narrow walls. Millimetres.
struct ViewHint {
    int32_t distance = 0; // Behind the person. 0 in the open: no hint.
    int32_t shoulder = 0; // To their side.
    int32_t raise = 0;    // Higher than usual.
    bool operator==(const ViewHint&) const = default;
};
inline constexpr ViewHint HomeView{1100, 280, 0}, StairView{850, 250, 0}, WideView{1700, 400, 0};
inline constexpr int32_t WideRoom = 6000; // The short side of a room with space to step back in.

// For every room of every floor. A home, shop or firm has one view on each of
// its floors, so nothing moves from room to room, and so do the stairs and
// passages they share. Depends on the plan alone.
std::vector<std::vector<ViewHint>> viewHints(const Building&);

} // namespace be::building
