#include "Modules/Building/View.hpp"

#include <algorithm>

namespace be::building {

std::vector<std::vector<ViewHint>> viewHints(const Building& b) {
    std::vector<std::vector<ViewHint>> out;
    for (const Floor& f : b.floors) {
        const auto open = [](RoomType t) { return openAir(t) || t == RoomType::Arcade; };
        // Whether a holder has a room with space on this floor.
        const auto wide = [&](int32_t household) {
            return std::ranges::any_of(f.rooms, [&](const Room& r) {
                return r.household == household && !open(r.type) && std::min(r.box.width(), r.box.depth()) > WideRoom;
            });
        };
        std::vector<ViewHint>& views = out.emplace_back();
        for (const Room& r : f.rooms)
            views.push_back(open(r.type) ? ViewHint{} : wide(r.household) ? WideView : r.household < 0 ? StairView : HomeView);
    }
    return out;
}

} // namespace be::building
