#pragma once

#include "Modules/BuildingKit/Furnishing.hpp"
#include "Modules/BuildingKit/Builder.hpp"

// What the makers of furniture share. Not part of the public interface.
namespace be::building::kit {

struct Stuff {
    Surface surface = Surface::Board;
    glm::vec3 tint{1};
};
Stuff timber(int hue), panelling(int hue), fabric(int hue), enamel(int hue);
inline const Stuff metal{Surface::Steel, {1, 1, 1}}, iron{Surface::Railing, {1, 1, 1}}, glazing{Surface::Glass, {1, 1, 1}},
    dark{Surface::Pane, {1, 1, 1}}, carton{Surface::Board, {.33f, .225f, .13f}}, china{Surface::Ceramic, {1, 1, 1}};

// Draws one level of a shape. Plainer levels leave out what is thin.
class Bench {
public:
    Bench(Builder& to, int lod) : b(to), level(lod) {}
    Builder& b;
    int level;
    void board(Stuff, glm::vec3 low, glm::vec3 high, uint32_t sides = Builder::All);
    void pad(Stuff, glm::vec3 low, glm::vec3 high, float round); // Its edges rounded off.
    void rod(Stuff, glm::vec3 a, glm::vec3 z, float radius, int sides = 8, bool ends = true);
    void turned(Stuff, glm::vec3 at, std::span<const glm::vec2> profile, int sides, glm::vec2 oval = {1, 1});
    // A box without a front: back, sides, bottom and top, `t` thick.
    void carcass(Stuff, glm::vec3 low, glm::vec3 high, float t, bool top = true);
    // A top with a hole in it, given by its corners in plan.
    void top(Stuff, glm::vec3 low, glm::vec3 high, glm::vec2 holeLow, glm::vec2 holeHigh);
    void legs(Stuff, glm::vec3 low, glm::vec3 high, float thick); // Four square ones in the corners.
    void solid(glm::vec3 low, glm::vec3 high); // What people bump into. Only the first level's counts.
private:
    bool shows(glm::vec3 size) const;
};

// A shape with its plainer levels, made only if nothing else has the key.
uint32_t cut(Library&, const Library::Key&, const std::function<void(Bench&)>&);

enum class Front : uint8_t { Flat, Panelled, Mirror, Glazed, Louvred, Cloth, Fridge };

class Workshop {
public:
    Workshop(Library&, const FurnitureMake&, int looks, int hues);
    const FurnitureMake make;
    FurnitureModel model;
    int look = 0, hue = 0;
    float w = 0, d = 0; // Metres.

    using Work = std::function<void(Bench&)>;
    // `extra` is whatever else than its type, size, look and hue the work depends on.
    void body(float height, const Work&, int extra = 0);
    void add(FurniturePart, int id, const Work&, int extra = 0);
    // Doors and drawers stand with their front at z. A door hangs from its left
    // or right edge; `x` is where it begins on the left.
    void door(float x, float y, float z, float width, float height, Front, Stuff, bool right = false);
    void sliding(float x, float y, float z, float width, float height, Front, Stuff, float by);
    void drawer(float x, float y, float z, float width, float height, float depth, Stuff);
    void doors(float x, float y, float z, float width, float height, int count, Front, Stuff); // In pairs that meet.

private:
    Library& library;
    uint32_t front(float width, float height, Front, Stuff, bool right);
    uint32_t cut(const Library::Key&, const Work&);
};

FurnitureModel wardrobe(Library&, const FurnitureMake&), shoeCabinet(Library&, const FurnitureMake&), fridge(Library&, const FurnitureMake&),
    kitchenUnit(Library&, const FurnitureMake&), tvStand(Library&, const FurnitureMake&), desk(Library&, const FurnitureMake&),
    shelf(Library&, const FurnitureMake&), counter(Library&, const FurnitureMake&);
FurnitureModel bed(Library&, const FurnitureMake&), sofa(Library&, const FurnitureMake&), table(Library&, const FurnitureMake&),
    basin(Library&, const FurnitureMake&), toilet(Library&, const FurnitureMake&), shower(Library&, const FurnitureMake&);
FurnitureModel workstation(Library&, const FurnitureMake&), meetingTable(Library&, const FurnitureMake&), stall(Library&, const FurnitureMake&),
    urinal(Library&, const FurnitureMake&);
FurnitureModel bicycle(Library&, const FurnitureMake&), clutter(Library&, const FurnitureMake&);

} // namespace be::building::kit
