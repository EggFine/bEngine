#include "Modules/World/Noise.hpp"
#include "Modules/World/UrbanDetail.hpp"

#include <algorithm>

namespace be::world::urban {

int64_t Quad::length(int side) const {
    const int64_t dx = x[(side + 1) % 4] - x[side], dz = z[(side + 1) % 4] - z[side];
    return int64_t(isqrt(uint64_t(dx * dx + dz * dz)));
}

bool inset(const Quad& q, const int64_t (&by)[4], Quad& out) {
    // Each side moves inwards along its normal; new corners are where
    // neighbouring moved sides meet.
    int64_t px[4], pz[4], dx[4], dz[4];
    for (int i = 0; i < 4; ++i) {
        dx[i] = q.x[(i + 1) % 4] - q.x[i], dz[i] = q.z[(i + 1) % 4] - q.z[i];
        const int64_t len = std::max<int64_t>(1, q.length(i));
        px[i] = q.x[i] - dz[i] * by[i] / len, pz[i] = q.z[i] + dx[i] * by[i] / len;
    }
    for (int i = 0; i < 4; ++i) {
        const int a = (i + 3) % 4, b = i; // Corner i joins side a and side b.
        const int64_t den = dx[a] * dz[b] - dz[a] * dx[b];
        if (den <= 0) return false;
        const int64_t num = (px[b] - px[a]) * dz[b] - (pz[b] - pz[a]) * dx[b];
        out.x[i] = px[a] + dx[a] * num / den, out.z[i] = pz[a] + dz[a] * num / den;
        out.edge[i] = q.edge[i];
    }
    // Still convex and turning the same way, with every side shorter.
    for (int i = 0; i < 4; ++i) {
        const int64_t ax = out.x[(i + 1) % 4] - out.x[i], az = out.z[(i + 1) % 4] - out.z[i];
        const int64_t bx = out.x[(i + 2) % 4] - out.x[(i + 1) % 4], bz = out.z[(i + 2) % 4] - out.z[(i + 1) % 4];
        if (ax * bz - az * bx <= 0 || ax * dx[i] + az * dz[i] <= 0) return false;
    }
    return true;
}

// Cuts a quad across its longer direction, at `ta` on one side and `tb` on
// the opposite one, into `a` and `b`. Returns the line of the cut.
std::array<int64_t, 4> cutAcross(const Quad& q, StreetKind cut, int32_t ta, int32_t tb, Quad& a, Quad& b) {
    int64_t ax, az, bx, bz;
    if ((q.length(0) + q.length(2)) / 2 >= (q.length(1) + q.length(3)) / 2) { // Cut sides 0 and 2.
        ax = lerp64(q.x[0], q.x[1], ta), az = lerp64(q.z[0], q.z[1], ta);
        bx = lerp64(q.x[3], q.x[2], tb), bz = lerp64(q.z[3], q.z[2], tb);
        a = {{q.x[0], ax, bx, q.x[3]}, {q.z[0], az, bz, q.z[3]}, {q.edge[0], cut, q.edge[2], q.edge[3]}};
        b = {{ax, q.x[1], q.x[2], bx}, {az, q.z[1], q.z[2], bz}, {q.edge[0], q.edge[1], q.edge[2], cut}};
    } else { // Cut sides 1 and 3.
        ax = lerp64(q.x[1], q.x[2], ta), az = lerp64(q.z[1], q.z[2], ta);
        bx = lerp64(q.x[0], q.x[3], tb), bz = lerp64(q.z[0], q.z[3], tb);
        a = {{q.x[0], q.x[1], ax, bx}, {q.z[0], q.z[1], az, bz}, {q.edge[0], q.edge[1], cut, q.edge[3]}};
        b = {{bx, ax, q.x[2], q.x[3]}, {bz, az, q.z[2], q.z[3]}, {cut, q.edge[1], q.edge[2], q.edge[3]}};
    }
    return {ax, az, bx, bz};
}

// Alleys divide a quad until it is short enough. Every cut ends on a side, so
// each block touches streets all round and its streets are connected.
void subdivide(const Quad& q, const Style& look, det::Rng& rng, std::vector<Quad>& leaves, std::vector<std::array<int64_t, 4>>& cuts, int depth) {
    const int64_t across = (q.length(0) + q.length(2)) / 2, along = (q.length(1) + q.length(3)) / 2;
    const bool wide = across >= along; // As `cutAcross` decides.
    const int64_t shorter = wide ? std::min(q.length(0), q.length(2)) : std::min(q.length(1), q.length(3));
    const auto needs = [&](StreetKind beside) { return look.row + 20 + (look.width[int(beside)] + look.width[int(StreetKind::Alley)]) / 2; };
    const int64_t first = needs(q.edge[wide ? 3 : 0]), second = needs(q.edge[wide ? 1 : 2]);
    if (std::max(across, along) <= look.alley || shorter < first + second || depth > 10) {
        leaves.push_back(q);
        return;
    }
    const int32_t least = int32_t(first * One / shorter), most = One - int32_t(second * One / shorter);
    const int32_t ta = clampFixed(One / 2 + rng.range(-look.skew, look.skew), least, most);
    const int32_t tb = clampFixed(ta + rng.range(-look.skew / 2, look.skew / 2), least, most);
    Quad a, b;
    cuts.push_back(cutAcross(q, StreetKind::Alley, ta, tb, a, b));
    subdivide(a, look, rng, leaves, cuts, depth + 1);
    subdivide(b, look, rng, leaves, cuts, depth + 1);
}

// Local streets lie on two families of lines shared by the whole world, one
// running roughly north to south and one east to west. A line's place, and
// its wobble in crooked quarters, depend only on its number, so superblocks
// on either side of an arterial cut it at the same point and their streets
// meet across it.
namespace {

enum Family : uint64_t { NorthSouth = 311, EastWest };

int64_t linePos(uint64_t seed, uint64_t family, int64_t k, int64_t along, int64_t spacing, int64_t wobble) {
    det::Rng rng(det::child(det::child(seed, family), uint64_t(k)));
    const int64_t base = k * spacing + rng.range(-int32_t(spacing / 8), int32_t(spacing / 8));
    if (!wobble) return base;
    return base + int64_t(valueNoise(det::child(det::child(seed, family + 10), uint64_t(k)), 0, along, 4000)) * wobble / One;
}

} // namespace

// Cuts a quad along every line of both families that crosses it far enough
// from its sides; leaves are blocks. `ox`, `oz` place the local quad.
void gridCut(uint64_t seed, const Quad& whole, int64_t ox, int64_t oz, int64_t spacing, int64_t wobble, std::vector<Quad>& leaves,
             std::vector<std::array<int64_t, 4>>& cuts) {
    // Wide spacings would find no line at all this far from both sides of a
    // superblock.
    const int64_t margin = std::min<int64_t>(spacing * 45 / 100, 1100);
    // North-south lines cut sides 0 (south, c0 to c1) and 2 (north, c3 to c2).
    std::vector<Quad> strips;
    Quad rest = whole;
    const int64_t lowX = std::min(whole.x[0], whole.x[3]) + ox, highX = std::max(whole.x[1], whole.x[2]) + ox;
    for (int64_t k = floorDiv(lowX, spacing) - 1; k <= floorDiv(highX, spacing) + 1; ++k) {
        const int64_t xs = linePos(seed, NorthSouth, k, (rest.z[0] + rest.z[1]) / 2 + oz, spacing, wobble) - ox;
        const int64_t xn = linePos(seed, NorthSouth, k, (rest.z[3] + rest.z[2]) / 2 + oz, spacing, wobble) - ox;
        if (xs - rest.x[0] < margin || rest.x[1] - xs < margin || xn - rest.x[3] < margin || rest.x[2] - xn < margin) continue;
        const int64_t ax = xs, az = rest.z[0] + (rest.z[1] - rest.z[0]) * (xs - rest.x[0]) / (rest.x[1] - rest.x[0]);
        const int64_t bx = xn, bz = rest.z[3] + (rest.z[2] - rest.z[3]) * (xn - rest.x[3]) / (rest.x[2] - rest.x[3]);
        strips.push_back({{rest.x[0], ax, bx, rest.x[3]}, {rest.z[0], az, bz, rest.z[3]}, {rest.edge[0], StreetKind::Local, rest.edge[2], rest.edge[3]}});
        rest = {{ax, rest.x[1], rest.x[2], bx}, {az, rest.z[1], rest.z[2], bz}, {rest.edge[0], rest.edge[1], rest.edge[2], StreetKind::Local}};
        cuts.push_back({ax, az, bx, bz});
    }
    strips.push_back(rest);
    // East-west lines cut sides 1 (c1 to c2) and 3 (c0 to c3) of each strip.
    for (Quad strip : strips) {
        const int64_t lowZ = std::min(strip.z[0], strip.z[1]) + oz, highZ = std::max(strip.z[2], strip.z[3]) + oz;
        for (int64_t k = floorDiv(lowZ, spacing) - 1; k <= floorDiv(highZ, spacing) + 1; ++k) {
            const int64_t ze = linePos(seed, EastWest, k, (strip.x[1] + strip.x[2]) / 2 + ox, spacing, wobble) - oz;
            const int64_t zw = linePos(seed, EastWest, k, (strip.x[0] + strip.x[3]) / 2 + ox, spacing, wobble) - oz;
            if (ze - strip.z[1] < margin || strip.z[2] - ze < margin || zw - strip.z[0] < margin || strip.z[3] - zw < margin) continue;
            const int64_t ax = strip.x[1] + (strip.x[2] - strip.x[1]) * (ze - strip.z[1]) / (strip.z[2] - strip.z[1]), az = ze;
            const int64_t bx = strip.x[0] + (strip.x[3] - strip.x[0]) * (zw - strip.z[0]) / (strip.z[3] - strip.z[0]), bz = zw;
            leaves.push_back({{strip.x[0], strip.x[1], ax, bx}, {strip.z[0], strip.z[1], az, bz}, {strip.edge[0], strip.edge[1], StreetKind::Local, strip.edge[3]}});
            strip = {{bx, ax, strip.x[2], strip.x[3]}, {bz, az, strip.z[2], strip.z[3]}, {StreetKind::Local, strip.edge[1], strip.edge[2], strip.edge[3]}};
            cuts.push_back({ax, az, bx, bz});
        }
        leaves.push_back(strip);
    }
}

int64_t wobble(Region r) {
    // Crooked quarters bend their streets by up to a sixth of the spacing.
    return r == Region::OldCity ? style(r).block / 6 : r == Region::Town ? style(r).block / 10 : 0;
}

Line nearestLine(uint64_t seed, Region region, const Street& s) {
    const int64_t x = (s.ax + s.bx) / 2, z = (s.az + s.bz) / 2, spacing = style(region).block;
    Line best{std::abs(s.bz - s.az) > std::abs(s.bx - s.ax), 0, INT64_MAX};
    const int64_t across = best.upright ? x : z, along = best.upright ? z : x;
    for (int64_t k = floorDiv(across, spacing) - 1; k <= floorDiv(across, spacing) + 2; ++k)
        if (const int64_t off = std::abs(linePos(seed, best.upright ? NorthSouth : EastWest, k, along, spacing, wobble(region)) - across); off < best.off) best.number = k, best.off = off;
    return best;
}

int64_t area(const Quad& q) {
    int64_t twice = 0;
    for (int i = 0; i < 4; ++i) twice += q.x[i] * q.z[(i + 1) % 4] - q.x[(i + 1) % 4] * q.z[i];
    return twice / 2;
}

bool inside(const Quad& q, int64_t x, int64_t z) {
    for (int i = 0; i < 4; ++i) {
        const int64_t ex = q.x[(i + 1) % 4] - q.x[i], ez = q.z[(i + 1) % 4] - q.z[i];
        if (ex * (z - q.z[i]) - ez * (x - q.x[i]) < 0) return false;
    }
    return true;
}

} // namespace be::world::urban
