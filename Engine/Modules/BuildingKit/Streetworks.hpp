#pragma once

#include "Modules/BuildingKit/Kit.hpp"

// What stands along a street, made in code and shared like the pieces of a
// building: equal specifications give the same shape. Metres. A thing's frame
// has its origin on the ground, X along the street and +Z towards the roadway.
namespace be::building::kit {

enum class StreetThing : uint8_t {
    Lamp,    // One arm over the roadway; two arms, for a median; an old concrete one.
    Pole,    // Low voltage; medium voltage over low; a transformer on a platform between two.
    BusStop, // A shelter; a sign on a post.
    Bin,     // A pair under a roof; one on wheels; a steel skip.
    Barrier, // Railings; a concrete block; one of plastic; the steel rail of a highway. As long as `length`.
    Count
};
inline constexpr int StreetThings = int(StreetThing::Count);
int streetLooks(StreetThing); // How many there are of each, in the order above.

enum class StreetWear : uint8_t { Sound, Struck, Down }; // Leaning or broken; on the ground.

struct StreetMake {
    StreetThing type = StreetThing::Lamp;
    uint8_t look = 0, paint = 0; // Any number: they wrap round.
    StreetWear wear = StreetWear::Sound;
    int32_t length = 3000; // Millimetres, of barriers.
    bool lamp = false;     // A street lamp hangs on the pole.
};
uint32_t streetShape(Library&, const StreetMake&);
float streetReach(const StreetMake&); // Metres it is worth drawing from.

// Where wires hang on a pole, in its frame: those of the low voltage first,
// from the pavement to the roadway. None on one that is down.
std::vector<glm::vec3> hooks(const StreetMake&);

// A flat place for writing on, seen from right x up. `right` runs along the text.
struct Plate {
    glm::vec3 corner{}, right{1, 0, 0}, up{0, 1, 0}; // The lower left corner.
    float width = 0, height = 0;
};
std::vector<Plate> plates(const StreetMake&);

// Wires that hang from one end to the other along +X. Millimetres; rounded to
// decimetres, spans of a street share their shapes.
struct SpanMake {
    // One wire from the origin, such as to a house; the low voltage of two
    // poles, from the foot of the first; that and the medium voltage above.
    enum Lines : uint8_t { Single, LowVoltage, Both } lines = Single;
    int32_t length = 0, rise = 0; // To where the far end hangs, or stands.
    int32_t sag = 500;            // Below the straight line, in the middle.
};
uint32_t spanShape(Library&, const SpanMake&);
float spanReach(const SpanMake&);

} // namespace be::building::kit
