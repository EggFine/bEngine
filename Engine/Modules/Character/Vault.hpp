#pragma once
#include <glm/glm.hpp>
#include <array>
#include <cstddef>
#include <optional>
// The way over something low with ground behind it: a window sill, a garden wall, a
// railing, a counter or a table. The body passes above it as low as a crouched one. Out of
// a window it may also end on a ledge as high as the sill.
namespace be::character {
class Motor;
struct Vault {
    static constexpr size_t Points=7;
    // The feet, that is the lowest point of the body: where it sets off, before the
    // obstacle, on the way up, over both edges, on the way down and at the end.
    std::array<glm::vec3,Points> way{};
    std::array<float,Points> when{}; // Seconds.
    glm::vec3 grip{};    // The middle of the near edge, where the hands go.
    glm::vec3 beyond{};  // The same of the far edge.
    float heading{};     // Straight over it.
    float height{};      // Of the top above the feet at the start.
    float drop{};        // From the top to the ground behind.
    bool running{};      // In one go, with a hand on it. Otherwise climbed over.
    bool falls{};        // Ends in the air, as the ground is too far down to step onto.

    float seconds() const {return when.back();}
    glm::vec3 at(float time) const;       // The feet.
    glm::vec3 velocity(float time) const;
    float over(float time) const;         // 0 before the near edge, 1 behind the far one.
    void shift(glm::vec3 by);
};
struct VaultLimits {
    float lowest=.42f,highest=1.28f; // Of the top above the feet, on an adult.
    float pull=0;                    // The same for who gets up there by the arms first, from standing. None if lower.
    float deepest=1.05f;             // From edge to edge.
    float drop=3.f;                  // From the top to the ground behind.
    // Further down nobody means to go but to get away, and the body falls the rest. As deep
    // as `fall` through a window, that is with a wall again above the opening, and as deep as
    // `leap` over what has the sky above, though never at a run. There must be ground.
    float fall=0,leap=0;
    float slowness=1;                // Times as long as a fit person takes.
};
// Looks ahead of someone whose feet are at `feet` for something to go over, and
// makes sure that a crouched body fits all the way. `speed` in m/s decides how.
std::optional<Vault> findVault(const Motor&,glm::vec3 feet,float heading,float speed=0,float stature=1,const VaultLimits& ={});
}
