#include "Modules/World/Noise.hpp"
#include "Modules/World/UrbanDetail.hpp"

#include <algorithm>

namespace be::world {
namespace {

// The shore field lives on points 16 m apart, fixed to the world and kept in
// squares the size of a lattice cell.
constexpr int64_t Pace = 160;
constexpr int64_t Side = SuperblockSize / Pace; // Points along a square.
constexpr int32_t Inland = -5000;               // Nowhere near water.
// A promenade runs this far from the edge of a river. A lake pushes it back
// by its share of the ground within 48 m, some 30 to 35 m from the shore.
constexpr int32_t RiverSetback = 250;
constexpr int Radius = 3;
constexpr int Diameter = 2 * Radius + 1;
struct ShoreWeights {
    std::array<int64_t, Diameter * Diameter> value{};
    int64_t total{};
};
constexpr auto Weights = [] {
    ShoreWeights result;
    for (int b = -Radius; b <= Radius; ++b)
        for (int a = -Radius; a <= Radius; ++a) {
            const auto weight = std::max<int64_t>(0, 400 - int64_t(isqrt(uint64_t(a * a + b * b) * 10000)));
            result.value[size_t((b + Radius) * Diameter + a + Radius)] = weight;
            result.total += weight;
        }
    return result;
}();
// Bridges for arterials over a lake are at most this long.
constexpr int64_t LakeSpan = 1200;
// How far a promenade keeps to the town, and a street reaches out to it.
constexpr int64_t Beside = 1700, Stub = 1500;

int64_t apart(int64_t ax, int64_t az, int64_t bx, int64_t bz) {
    return int64_t(isqrt(uint64_t((ax - bx) * (ax - bx) + (az - bz) * (az - bz))));
}
bool deep(const Sample& s) { return s.water && !s.culvertable(); }

} // namespace

// How close water that takes a bridge is, at the points of one square:
// positive between the water and the promenade, negative behind it. Empty
// where there is none about.
const std::vector<int32_t>& Generator::shoreSquare(int64_t i, int64_t j) {
    const uint64_t key = cellKey(i, j);
    if (const auto it = shores_.find(key); it != shores_.end()) return it->second;
    std::vector<int32_t> out;
    const int64_t ox = i * SuperblockSize, oz = j * SuperblockSize;
    // Rivers by their course, which is quick to work out. Streams that run in
    // pipes under a city do not count there.
    constexpr int64_t Points = Side * Side;
    std::vector<int64_t> river(size_t(Points), Inland);
    bool rivers = false, lakes = false;
    std::array<int32_t, 25> least;
    for (int k = 0; k < 25; ++k) {
        const Sample s = sample(ox + (2 * (k % 5) + 1) * SuperblockSize / 10, oz + (2 * (k / 5) + 1) * SuperblockSize / 10);
        least[size_t(k)] = s.region == Region::NewCity || s.region == Region::OldCity ? CulvertFlow : RoadCulvertFlow;
        lakes = lakes || s.still || s.height < 300;
    }
    for (int64_t n = 0; n < 9 && !rivers; ++n)
        rivers = riverBank(ox + (n % 3) * SuperblockSize / 2, oz + (n / 3) * SuperblockSize / 2, RoadCulvertFlow) < SuperblockSize / 2;
    for (int64_t k = 0; rivers && k < Points; ++k) {
        const int64_t x = k % Side, z = k / Side;
        const int32_t bank = riverBank(ox + x * Pace, oz + z * Pace, least[size_t(z * 5 / Side * 5 + x * 5 / Side)]);
        river[size_t(k)] = RiverSetback - std::min<int64_t>(bank, RiverSetback - Inland);
    }
    // Lakes by the ground under water, where there may be one at all.
    for (int64_t nz = floorDiv(oz, RiverCell) - 1; nz <= floorDiv(oz + SuperblockSize, RiverCell) + 2 && !lakes; ++nz)
        for (int64_t nx = floorDiv(ox, RiverCell) - 1; nx <= floorDiv(ox + SuperblockSize, RiverCell) + 2 && !lakes; ++nx) lakes = riverInfo(nx, nz).lake != INT32_MIN;
    if (rivers || lakes) {
        out.resize(size_t(Points), Inland);
        for (int64_t k = 0; k < Points; ++k) out[size_t(k)] = int32_t(std::max<int64_t>(river[size_t(k)], Inland));
    }
    if (lakes) {
        constexpr int64_t Wide = Side + 2 * Radius;
        std::vector<uint8_t> wet(size_t(Wide * Wide));
        bool any = false;
        for (int64_t k = 0; k < Wide * Wide; ++k) {
            wet[size_t(k)] = stillWater(ox + (k % Wide - Radius) * Pace, oz + (k / Wide - Radius) * Pace);
            any |= wet[size_t(k)] != 0;
        }
        for (int64_t z = 0; any && z < Side; ++z)
            for (int64_t x = 0; x < Side; ++x) {
                // Points weigh less the further off they are, so the line runs smooth.
                int64_t under = 0;
                for (int b = 0; b < Diameter; ++b)
                    for (int a = 0; a < Diameter; ++a)
                        if (wet[size_t((z + b) * Wide + x + a)]) under += Weights.value[size_t(b * Diameter + a)];
                int32_t& v = out[size_t(z * Side + x)];
                v = std::max(v, int32_t(under ? under * 10000 / Weights.total - 400 : Inland));
            }
        if (!any && !rivers) out.clear();
    }
    return shores_.emplace(key, std::move(out)).first->second;
}

int32_t Generator::shorePoint(int64_t x, int64_t z) {
    const int64_t i = floorDiv(x, Side), j = floorDiv(z, Side);
    const auto& square = shoreSquare(i, j);
    return square.empty() ? Inland : square[size_t((z - j * Side) * Side + (x - i * Side))];
}

int32_t Generator::shore(int64_t gx, int64_t gz) {
    const int64_t x = floorDiv(gx, Pace), z = floorDiv(gz, Pace);
    const int64_t u = gx - x * Pace, w = gz - z * Pace;
    const int64_t a = shorePoint(x, z), b = shorePoint(x + 1, z), c = shorePoint(x, z + 1), d = shorePoint(x + 1, z + 1);
    return int32_t(((a * (Pace - u) + b * u) * (Pace - w) + (c * (Pace - u) + d * u) * w) / (Pace * Pace));
}

// Whether a street may run on over the stretch from one point to another
// that has no blocks: over dry land always; an arterial also over a river,
// and over a lake where it is narrow.
bool Generator::spans(int64_t ax, int64_t az, int64_t bx, int64_t bz, bool arterial) {
    const int64_t length = apart(ax, az, bx, bz);
    int64_t lake = 0;
    for (int64_t t = 0; t <= length; t += 40) {
        const Sample s = sample(ax + (bx - ax) * t / std::max<int64_t>(length, 1), az + (bz - az) * t / std::max<int64_t>(length, 1));
        if (!deep(s)) {
            lake = 0;
            continue;
        }
        if (!arterial) return false;
        if (s.still && (lake += 40) > LakeSpan) return false;
    }
    return true;
}

// Joins the stretches of a line that have blocks into streets, across every
// gap a street may span.
std::vector<Generator::Run> Generator::runs(std::vector<Stretch> stretches, bool arterial) {
    std::ranges::sort(stretches, {}, [](const Stretch& s) { return std::pair(s.from, s.to); });
    std::vector<Run> out;
    int64_t end = 0;
    for (const Stretch& s : stretches) {
        const bool joins = !out.empty() && (s.from <= end + 5 || spans(out.back().line[2], out.back().line[3], s.line[0], s.line[1], arterial));
        if (!joins) {
            out.push_back({s.line, {s.owner}});
            end = s.to;
            continue;
        }
        out.back().owners.push_back(s.owner);
        if (s.to > end) end = s.to, out.back().line[2] = s.line[2], out.back().line[3] = s.line[3];
    }
    return out;
}

// The road along the water in one square: the zero line of the shore field,
// wherever a town stands behind it.
std::vector<std::array<int64_t, 4>> Generator::promenade(int64_t i, int64_t j) {
    std::vector<std::array<int64_t, 4>> out;
    bool any = false;
    for (int64_t b = j; b <= j + 1; ++b)
        for (int64_t a = i; a <= i + 1; ++a) any = any || !shoreSquare(a, b).empty();
    if (!any) return out;
    for (int64_t z = j * Side; z < (j + 1) * Side; ++z)
        for (int64_t x = i * Side; x < (i + 1) * Side; ++x) {
            const int32_t v[4] = {shorePoint(x, z), shorePoint(x + 1, z), shorePoint(x + 1, z + 1), shorePoint(x, z + 1)};
            // Where the line crosses each side, measured from the lower corner
            // so that both squares on it agree.
            std::array<std::array<int64_t, 2>, 4> cross{};
            int found[4], n = 0;
            const auto between = [&](int64_t ax, int64_t az, int32_t p, int64_t bx, int64_t bz, int32_t q) {
                const int64_t t = int64_t(p) * One / (int64_t(p) - q);
                return std::array<int64_t, 2>{ax * Pace + (bx - ax) * Pace * t / One, az * Pace + (bz - az) * Pace * t / One};
            };
            if ((v[0] >= 0) != (v[1] >= 0)) cross[0] = between(x, z, v[0], x + 1, z, v[1]), found[n++] = 0;
            if ((v[1] >= 0) != (v[2] >= 0)) cross[1] = between(x + 1, z, v[1], x + 1, z + 1, v[2]), found[n++] = 1;
            if ((v[3] >= 0) != (v[2] >= 0)) cross[2] = between(x, z + 1, v[3], x + 1, z + 1, v[2]), found[n++] = 2;
            if ((v[0] >= 0) != (v[3] >= 0)) cross[3] = between(x, z, v[0], x, z + 1, v[3]), found[n++] = 3;
            const auto add = [&](int p, int q) {
                const auto &a = cross[size_t(p)], &b = cross[size_t(q)];
                if (apart(a[0], a[1], b[0], b[1]) >= 3) out.push_back({a[0], a[1], b[0], b[1]});
            };
            if (n == 2) add(found[0], found[1]);
            else if (n == 4) add(0, v[0] >= 0 ? 3 : 1), add(2, v[0] >= 0 ? 1 : 3); // Two corners of water apart.
        }
    std::erase_if(out, [&](const auto& s) { return !townBehind((s[0] + s[2]) / 2, (s[1] + s[3]) / 2); });
    return out;
}

// Whether blocks of a town stand close by on the same side of the water.
const Generator::District* Generator::townBehind(int64_t gx, int64_t gz) {
    const int64_t ni = floorDiv(gx, SuperblockSize), nj = floorDiv(gz, SuperblockSize);
    int64_t best = Beside, bx = 0, bz = 0;
    const District* town = nullptr;
    for (int64_t j = nj - 1; j <= nj + 1; ++j)
        for (int64_t i = ni - 1; i <= ni + 1; ++i) {
            const District& d = district(i, j);
            for (const Block& b : d.blocks)
                for (size_t e = 0; e < 4; ++e) {
                    const size_t n = (e + 1) % 4;
                    const int64_t dx = b.x[n] - b.x[e], dz = b.z[n] - b.z[e];
                    const int64_t t = clampFixed(((gx - b.x[e]) * dx + (gz - b.z[e]) * dz) * One / std::max<int64_t>(1, dx * dx + dz * dz), 0, One);
                    const int64_t px = b.x[e] + dx * t / One, pz = b.z[e] + dz * t / One;
                    if (const int64_t off = apart(px, pz, gx, gz); off < best) best = off, bx = px, bz = pz, town = &d;
                }
        }
    for (int k = 1; town && k < 8; ++k)
        if (shore(bx + (gx - bx) * k / 8, bz + (gz - bz) * k / 8) > 80) return nullptr; // Some slack on a bend.
    return town;
}

// The promenade in the square of a superblock, cut where an arterial crosses
// it on its way over the water.
void Generator::addPromenade(Superblock& sb) {
    auto lines = promenade(sb.i, sb.j);
    if (lines.empty()) return;
    for (int64_t j = sb.j - 1; j <= sb.j + 2; ++j)
        for (int64_t i = sb.i - 1; i <= sb.i + 2; ++i)
            for (const int side : {0, 3})
                for (const Run& r : along(i, j, side)) {
                    const auto& c = r.line;
                    for (size_t n = 0, end = lines.size(); n < end; ++n) {
                        const auto s = lines[n];
                        const int64_t dx = s[2] - s[0], dz = s[3] - s[1], ex = c[2] - c[0], ez = c[3] - c[1], den = dx * ez - dz * ex;
                        if (!den) continue;
                        const int64_t t = ((c[0] - s[0]) * ez - (c[1] - s[1]) * ex) * One / den, u = ((c[0] - s[0]) * dz - (c[1] - s[1]) * dx) * One / den;
                        if (t <= 0 || t >= One || u < 0 || u > One) continue;
                        const int64_t x = s[0] + dx * t / One, z = s[1] + dz * t / One;
                        lines[n] = {s[0], s[1], x, z};
                        lines.push_back({x, z, s[2], s[3]});
                    }
                }
    for (const auto& c : lines) {
        const District* town = townBehind((c[0] + c[2]) / 2, (c[1] + c[3]) / 2);
        if (!town || apart(c[0], c[1], c[2], c[3]) < 3) continue;
        if (!sb.built) sb.built = true, sb.settlement = town->settlement, sb.region = uint8_t(town->region);
        Street s{c[0], c[1], c[2], c[3], StreetKind::Local, urban::style(town->region).width[int(StreetKind::Local)], 0, false, false, false};
        measure(s);
        if (!s.bridge) sb.streets.push_back(s); // Not over the mouth of a culvert.
    }
}

// Where a street that ends short of the water meets the promenade: straight
// on from (ax, az) to its end at (bx, bz), to the nearest corner of it.
bool Generator::toPromenade(int64_t ax, int64_t az, int64_t& bx, int64_t& bz) {
    const int64_t length = std::max<int64_t>(1, apart(ax, az, bx, bz)), dx = bx - ax, dz = bz - az;
    for (int64_t t = 20; t <= Stub; t += 20) {
        const int64_t x = bx + dx * t / length, z = bz + dz * t / length;
        if (shore(x, z) < 0) continue;
        const int64_t cx = floorDiv(x, Pace), cz = floorDiv(z, Pace);
        int64_t best = 400, px = 0, pz = 0;
        const auto consider = [&](int64_t qx, int64_t qz, int64_t rx, int64_t rz) {
            const int32_t p = shorePoint(qx, qz), q = shorePoint(rx, rz);
            if ((p >= 0) == (q >= 0)) return;
            const int64_t s = int64_t(p) * One / (int64_t(p) - q);
            const int64_t ux = qx * Pace + (rx - qx) * Pace * s / One, uz = qz * Pace + (rz - qz) * Pace * s / One;
            if (const int64_t off = apart(ux, uz, x, z); off < best) best = off, px = ux, pz = uz;
        };
        for (int64_t b = cz - 1; b <= cz + 2; ++b)
            for (int64_t a = cx - 1; a <= cx + 2; ++a) consider(a, b, a + 1, b), consider(a, b, a, b + 1);
        if (best == 400 || !townBehind(px, pz)) return false;
        bx = px, bz = pz;
        return true;
    }
    return false;
}

} // namespace be::world
