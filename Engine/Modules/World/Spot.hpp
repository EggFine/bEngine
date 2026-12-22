#pragma once

#include "Modules/World/Noise.hpp"
#include "Modules/World/Urban.hpp"

#include <algorithm>
#include <cstdint>

// Points and distances in decimetres, for what is put up along the streets.
namespace be::world {

struct Spot { int64_t x = 0, z = 0; };

inline int64_t apart(Spot a, Spot b) { return int64_t(isqrt(uint64_t((a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z)))); }

// How far along a stretch, fixed point, the place nearest to a point is.
inline int64_t share(Spot a, Spot b, Spot p) {
    const int64_t dx = b.x - a.x, dz = b.z - a.z;
    return std::clamp<int64_t>(((p.x - a.x) * dx + (p.z - a.z) * dz) * One / std::max<int64_t>(1, dx * dx + dz * dz), 0, One);
}
inline Spot between(Spot a, Spot b, int64_t t) { return {a.x + (b.x - a.x) * t / One, a.z + (b.z - a.z) * t / One}; }

// From a point to the middle of a street.
inline int64_t offMiddle(const Street& s, Spot p) {
    const Spot a{s.ax, s.az}, b{s.bx, s.bz};
    return apart(between(a, b, share(a, b, p)), p);
}

} // namespace be::world
