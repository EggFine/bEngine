#pragma once
#include "Modules/BuildingKit/Furnishing.hpp"

#include <glm/glm.hpp>
#include <optional>
#include <span>
#include <vector>

namespace be::building::kit {

// How far each of its parts stands open for whoever wants to see all that is in
// it: doors wide, sliding ones to one side, the lower of two drawers further out.
std::vector<float> allOpen(const FurnitureModel&);

// The room for things in a piece of furniture whose parts stand open. It is read
// off the triangles, so nobody has to say where the boards of a new piece are.
// In the frame of the furniture, see FurniturePart. Metres.
class Storage {
public:
    // `open` has one entry for every part, from 0 to 1.
    Storage(const Library&, const FurnitureModel&, std::span<const float> open);
    // Finds a place for something this tall that stands on a rectangle of this
    // half size, and takes it: on a board, in a drawer or underneath rather than
    // on top, and where somebody before the piece sees it. The middle of its foot,
    // or nothing when there is no such place left.
    std::optional<glm::vec3> put(glm::vec2 half, float tall);

private:
    struct Sample {
        float y = 0;
        bool up = false;    // The surface faces up.
        bool clear = false; // Glass: it stops things, but not the view.
        bool moves = false; // Of a part that opens.
    };
    using Cell = std::vector<Sample>; // From below.
    [[nodiscard]] glm::ivec2 cellAt(float x, float z) const;
    [[nodiscard]] const Cell* cell(int x, int z) const;
    [[nodiscard]] bool fits(glm::vec3 at, glm::vec2 half, float tall) const;
    [[nodiscard]] bool seen(glm::vec3 at, float tall) const;

    glm::vec2 low_{};
    glm::ivec2 size_{};
    float front_ = 0; // Of the body.
    std::vector<Cell> cells_;
};

} // namespace be::building::kit
