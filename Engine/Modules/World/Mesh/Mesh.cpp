#include "Modules/World/Mesh/Ground.hpp"
#include "Modules/World/Noise.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <iterator>

namespace be::world::mesh {

const char* name(Surface s) {
    constexpr const char* names[Surfaces] = {"grass", "jungle", "paddy", "field", "orchard", "dirt", "rock", "sand",
                                             "asphalt", "lane", "pavement", "yard", "pad", "concrete", "ballast", "water"};
    return names[size_t(s)];
}

// Patches hold no more than a few megabytes, and come out the same when asked
// for again. Only called where none is in use.
void Mesher::trim() {
    if (patches_.size() >= 256) patches_.clear();
}

std::shared_ptr<Patch> Mesher::bare(ChunkPos c) {
    std::shared_ptr<Patch>& p = patches_[cellKey(c.x, c.z)];
    if (!p) p = std::make_shared<Patch>(patch(*world_, Tile{0, c.x, c.z}));
    return p;
}

double Mesher::plotLevel(const Plot& p) {
    const WorldPos door = doorstep(p);
    const std::shared_ptr<Patch> street = bare(door.chunk);
    // The street alone: another plot's pad says nothing about it.
    const glm::dvec2 q(double(door.x) / 10, double(door.z) / 10);
    const double m = street->metres();
    const size_t cell = size_t(std::min(int(q.y / m), Patch::Cells - 1) * Patch::Cells + std::min(int(q.x / m), Patch::Cells - 1));
    for (const uint16_t k : street->over[cell])
        if (const Area& a = street->features.areas[k]; !a.pad && contains(a.ring, q)) return street->lie(&a, q);
    return street->bare(q);
}

namespace {

// From a corner of a ring, counted counter-clockwise, to the same corner of
// the ring a metre further out.
glm::dvec2 outwards(const Polygon& ring, size_t corner) {
    const size_t n = ring.size();
    const auto normal = [&](size_t e) {
        const glm::dvec2 d = glm::normalize(ring[(e + 1) % n] - ring[e]);
        return glm::dvec2(d.y, -d.x);
    };
    const glm::dvec2 a = normal((corner + n - 1) % n), b = normal(corner);
    return (a + b) / (1 + glm::dot(a, b));
}

} // namespace

// Asks the ground of whichever chunk each point lies in, so every tile that
// holds part of the pond comes to the same answer.
unsigned Mesher::leaks(const Pond& pond) {
    Polygon ring; // Metres from the first corner.
    for (size_t e = 0; e < 4; ++e) ring.push_back({double(pond.x[e] - pond.x[0]) / 10, double(pond.z[e] - pond.z[0]) / 10});
    unsigned sides = 0;
    for (size_t e = 0; e < 4; ++e) {
        const glm::dvec2 a = ring[e] + outwards(ring, e), b = ring[(e + 1) % 4] + outwards(ring, (e + 1) % 4);
        const int steps = std::max(1, int(glm::length(b - a)));
        for (int k = 0; k <= steps && !(sides >> e & 1); ++k) {
            const glm::dvec2 q = a + (b - a) * (double(k) / steps);
            const WorldPos at = WorldPos::at(pond.x[0] + std::llround(q.x * 10), pond.z[0] + std::llround(q.y * 10));
            if (bare(at.chunk)->bare({double(at.x) / 10, double(at.z) / 10}) < double(pond.level) / 100 + 0.1) sides |= 1u << e;
        }
    }
    return sides;
}

std::shared_ptr<const Patch> Mesher::ground(ChunkPos c) {
    const std::shared_ptr<Patch> p = bare(c);
    if (p->levelled) return p;
    std::vector<Area> areas;
    for (const Plot& plot : p->features.plots) {
        Area a;
        a.ring = outline(plot, p->ox, p->oz);
        a.low = a.high = a.ring.front();
        for (const glm::dvec2& q : a.ring) a.low = glm::min(a.low, q), a.high = glm::max(a.high, q);
        a.surface = Surface::Pad, a.pad = true, a.level = plotLevel(plot);
        areas.push_back(std::move(a));
    }
    // Plots lie on whole decimetres, so one in a row may reach a few
    // centimetres into the next. The higher one shows there and counts.
    std::ranges::stable_sort(areas, std::ranges::greater{}, &Area::level);
    // The beds and banks of ponds lie under everything a road brings.
    std::vector<Area> beds;
    for (const Pond& pond : p->features.ponds) {
        Area a;
        for (size_t e = 0; e < 4; ++e) a.ring.push_back({double(pond.x[e] - p->ox) / 10, double(pond.z[e] - p->oz) / 10});
        a.low = a.high = a.ring.front();
        for (const glm::dvec2& q : a.ring) a.low = glm::min(a.low, q), a.high = glm::max(a.high, q);
        a.surface = Surface::Dirt, a.pad = true, a.level = double(pond.level) / 100 - PondDepth;
        // Banks where there are none, one strip a side, mitred at the corners.
        const unsigned low = leaks(pond);
        for (size_t e = 0; e < 4; ++e) {
            if (!(low >> e & 1)) continue;
            const size_t next = (e + 1) % 4;
            Area bank;
            bank.ring = {a.ring[e] + outwards(a.ring, e) * BankWidth, a.ring[next] + outwards(a.ring, next) * BankWidth, a.ring[next], a.ring[e]};
            bank.low = bank.high = bank.ring.front();
            for (const glm::dvec2& q : bank.ring) bank.low = glm::min(bank.low, q), bank.high = glm::max(bank.high, q);
            bank.surface = Surface::Grass, bank.pad = true, bank.level = double(pond.level) / 100 + BankHeight;
            beds.push_back(std::move(bank));
        }
        beds.push_back(std::move(a));
    }
    // The mouth of a tunnel is roofed over, and the ground kept out of it.
    for (size_t k = 0; k < p->features.portals.size(); ++k) {
        const Portal& t = p->features.portals[k];
        const glm::dvec2 side = glm::dvec2(-t.in.y, t.in.x) * (t.half + PortalRoof), back = t.in * PortalDepth;
        Area a;
        a.ring = {t.at + side, t.at - side, t.at - side + back, t.at + side + back};
        a.low = a.high = a.ring.front();
        for (const glm::dvec2& q : a.ring) a.low = glm::min(a.low, q), a.high = glm::max(a.high, q);
        a.surface = Surface::Concrete, a.pad = true, a.level = t.height + PortalHeight + 0.5, a.portal = int(k);
        areas.push_back(std::move(a));
    }
    // Pads lie on top of everything.
    areas.insert(areas.end(), std::make_move_iterator(p->features.areas.begin()), std::make_move_iterator(p->features.areas.end()));
    areas.insert(areas.end(), std::make_move_iterator(beds.begin()), std::make_move_iterator(beds.end()));
    p->features.areas = std::move(areas);
    p->levelled = true;
    sort(*p);
    return p;
}

float Mesher::height(const WorldPos& at) {
    trim();
    return float(ground(at.chunk)->at({double(at.x) / 10, double(at.z) / 10}));
}

namespace {

bool deckOver(const Patch& p, glm::dvec2 q, float& height) {
    bool found = false;
    for (const Deck& d : p.features.decks) {
        if (!contains(d.ring(), q)) continue;
        const float h = float(d.height(q));
        height = found ? std::max(height, h) : h;
        found = true;
    }
    return found;
}

glm::dvec2 within(const Patch& p, float x, float z) {
    const double size = p.metres() * Patch::Cells;
    return {std::clamp(double(x), 0.0, size), std::clamp(-double(z), 0.0, size)};
}

} // namespace

bool Mesher::deck(const WorldPos& at, float& height) {
    trim();
    return deckOver(*bare(at.chunk), {double(at.x) / 10, double(at.z) / 10}, height);
}

float TileMesh::height(float x, float z) const { return ground ? float(ground->at(within(*ground, x, z))) : 0; }

bool TileMesh::deck(float x, float z, float& height) const { return ground && deckOver(*ground, within(*ground, x, z), height); }

std::vector<Placement> Mesher::plots(ChunkPos c) {
    trim();
    std::vector<Placement> out;
    const int64_t ox = int64_t(c.x) * ChunkSize, oz = int64_t(c.z) * ChunkSize;
    for (const Plot* p : world_->plots(c)) {
        Placement at;
        at.plot = *p;
        at.turn = glm::normalize(glm::vec2(float(p->dirX), float(p->dirZ)));
        at.yaw = std::atan2(at.turn.y, at.turn.x);
        at.ground = float(plotLevel(*p));
        at.centre = {float(p->gx - ox) / 10.0f, at.ground, -float(p->gz - oz) / 10.0f};
        // From the centre back along the front and out to the street.
        const float w = float(p->width) / 20.0f, d = float(p->depth) / 20.0f;
        at.corner = at.centre + glm::vec3(-at.turn.x * w + at.turn.y * d, 0, at.turn.y * w + at.turn.x * d);
        out.push_back(at);
    }
    return out;
}

} // namespace be::world::mesh
