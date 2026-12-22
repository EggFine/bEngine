#include "Modules/BuildingKit/Joinery.hpp"

#include "Core/Deterministic.hpp"
#include "Modules/Building/Space.hpp"

#include <algorithm>
#include <cmath>

namespace be::building::kit {
namespace {
constexpr float Reach = 20, FrontReach = 14; // Metres. Past the length of a home nothing indoors is worth drawing.
constexpr float PlainError = .0045f, BlockError = .009f; // Where plainer levels take over: at about 6 and 12 metres.
constexpr float Gap = .002f, Thick = .018f;
enum Kind : int32_t { FurniturePiece = 60, FrontPiece, DrawerPiece };

int32_t mm(float metres) { return int32_t(std::lround(metres * 1000)); }
void describe(Library::Key& key, Stuff s) {
    for (const int32_t v : {int32_t(s.surface), mm(s.tint.x), mm(s.tint.y), mm(s.tint.z)}) key.push_back(v);
}
template <size_t N> Stuff pick(Surface s, const glm::vec3 (&tints)[N], int hue) { return {s, tints[size_t(hue) % N]}; }
} // namespace

// What people in the south had in their homes: lacquered wood gone dark or
// orange, laminates gone yellow, washed out prints.
Stuff timber(int hue) {
    static constexpr glm::vec3 tints[] = {{1.15f, .80f, .60f}, {1.55f, 1.32f, 1.0f}, {.62f, .52f, .44f}, {1.15f, 1.08f, .96f}};
    return pick(Surface::Timber, tints, hue);
}
Stuff panelling(int hue) {
    static constexpr glm::vec3 tints[] = {{.50f, .45f, .35f}, {.38f, .285f, .19f}, {.52f, .505f, .46f}, {.36f, .375f, .355f}, {.13f, .095f, .07f}};
    return pick(Surface::Board, tints, hue);
}
Stuff fabric(int hue) {
    static constexpr glm::vec3 tints[] = {{.23f, .125f, .105f}, {.145f, .165f, .195f}, {.31f, .275f, .215f}, {.155f, .175f, .135f}, {.29f, .22f, .205f}};
    return pick(Surface::Cloth, tints, hue);
}
Stuff enamel(int hue) {
    static constexpr glm::vec3 tints[] = {{.95f, .91f, .80f}, {.58f, .68f, .58f}, {.80f, .80f, .79f}, {.42f, .20f, .17f}};
    return pick(Surface::Appliance, tints, hue);
}

bool Bench::shows(glm::vec3 size) const {
    if (!level) return true;
    std::array<float, 3> s{size.x, size.y, size.z};
    std::ranges::sort(s);
    return level == 1 ? s[1] > .014f : s[1] > .023f; // A table keeps its legs.
}
void Bench::board(Stuff s, glm::vec3 low, glm::vec3 high, uint32_t sides) {
    if (!shows(high - low)) return;
    b.tint = s.tint;
    b.box(s.surface, low, high, sides);
}
void Bench::pad(Stuff s, glm::vec3 low, glm::vec3 high, float round) {
    if (!shows(high - low)) return;
    b.tint = s.tint;
    if (level > 1) b.box(s.surface, low, high);
    else b.pad(s.surface, low, high, round);
}
void Bench::rod(Stuff s, glm::vec3 a, glm::vec3 z, float radius, int sides, bool ends) {
    if (!shows({radius * 2, radius * 2, glm::length(z - a)})) return;
    b.tint = s.tint;
    b.rod(s.surface, a, z, radius, level ? 4 : sides, ends && !level);
}
void Bench::turned(Stuff s, glm::vec3 at, std::span<const glm::vec2> profile, int sides, glm::vec2 oval) {
    float widest = 0, low = profile[0].y, high = low;
    for (const glm::vec2 p : profile) widest = std::max(widest, p.x), low = std::min(low, p.y), high = std::max(high, p.y);
    if (!shows({widest * 2, widest * 2, high - low})) return;
    b.tint = s.tint;
    b.lathe(s.surface, at, profile, level ? std::max(6, sides / 2) : sides, oval);
}
void Bench::carcass(Stuff s, glm::vec3 low, glm::vec3 high, float t, bool withTop) {
    using B = Builder;
    board(s, low, {low.x + t, high.y, high.z});
    board(s, {high.x - t, low.y, low.z}, high);
    board(s, {low.x + t, low.y, low.z}, {high.x - t, high.y, low.z + t * .5f}, B::Front | B::Back);
    board(s, {low.x + t, low.y, low.z + t * .5f}, {high.x - t, low.y + t, high.z}, B::Top | B::Bottom | B::Front);
    if (withTop) board(s, {low.x + t, high.y - t, low.z}, {high.x - t, high.y, high.z}, B::Top | B::Bottom | B::Front);
}
void Bench::top(Stuff s, glm::vec3 low, glm::vec3 high, glm::vec2 holeLow, glm::vec2 holeHigh) {
    board(s, low, {holeLow.x, high.y, high.z});
    board(s, {holeHigh.x, low.y, low.z}, high);
    board(s, {holeLow.x, low.y, low.z}, {holeHigh.x, high.y, holeLow.y});
    board(s, {holeLow.x, low.y, holeHigh.y}, {holeHigh.x, high.y, high.z});
}
void Bench::legs(Stuff s, glm::vec3 low, glm::vec3 high, float t) {
    for (const float x : {low.x, high.x - t})
        for (const float z : {low.z, high.z - t}) board(s, {x, low.y, z}, {x + t, high.y, z + t}, Builder::All & ~uint32_t(Builder::Top));
}
void Bench::solid(glm::vec3 low, glm::vec3 high) {
    if (level) return;
    b.solid = true;
    b.drawn = false;
    b.box(Surface::Board, low, high);
    b.solid = false;
    b.drawn = true;
}

Workshop::Workshop(Library& to, const FurnitureMake& m, int looks, int hues)
    : make(m), w(metres(m.width)), d(metres(m.depth)), library(to) {
    det::Rng rng(det::child(m.seed, 7));
    look = int(rng.below(uint32_t(looks)));
    hue = int(rng.below(uint32_t(hues)));
}
uint32_t Workshop::cut(const Library::Key& key, const Work& work) { return kit::cut(library, key, work); }
uint32_t cut(Library& library, const Library::Key& key, const std::function<void(Bench&)>& work) {
    return library.shape(key, [&](Builder& b) {
        b.solid = false;
        for (int level = 0; level < 3; ++level) {
            if (level) b.plainer(level == 1 ? PlainError : BlockError);
            Bench bench(b, level);
            work(bench);
        }
    });
}
void Workshop::body(float height, const Work& work, int extra) {
    model.height = height;
    add({}, 0, work, extra);
}
void Workshop::add(FurniturePart part, int id, const Work& work, int extra) {
    part.shape = cut({FurniturePiece, int32_t(make.type), make.width, make.depth, look, hue, id, extra}, work);
    model.parts.push_back(part);
}
uint32_t Workshop::front(float width, float height, Front kind, Stuff s, bool right) {
    Library::Key key{FrontPiece, mm(width), mm(height), int32_t(kind), right};
    describe(key, s);
    return cut(key, [=](Bench& k) {
        using B = Builder;
        // From its hinge at x = 0 to the free edge, whichever way that lies.
        const auto board = [&](Stuff m, float x0, float y0, float z0, float x1, float y1, float z1) {
            k.board(m, {right ? -x1 : x0, y0, z0}, {right ? -x0 : x1, y1, z1});
        };
        const float a = Gap, x = width - Gap, h = height - Gap, t = Thick, edge = std::min(.065f, width * .2f);
        // Where a hand takes hold of it.
        const float grip = height > 1.2f ? height * .5f : height > .55f ? height * .62f : height * .5f;
        const auto frame = [&](Stuff m) {
            board(m, a, a, -t, a + edge, h, 0);
            board(m, x - edge, a, -t, x, h, 0);
            board(m, a + edge, a, -t, x - edge, a + edge, 0);
            board(m, a + edge, h - edge, -t, x - edge, h, 0);
        };
        const auto handle = [&](Stuff m, float z) {
            if (k.level) return;
            board(m, x - .045f, grip - .05f, z + .018f, x - .035f, grip + .05f, z + .026f);
            for (const float y : {grip - .045f, grip + .035f}) board(m, x - .045f, y, z, x - .035f, y + .01f, z + .018f);
        };
        switch (kind) {
        case Front::Flat:
            board(s, a, a, -t, x, h, 0);
            handle(metal, 0);
            break;
        case Front::Panelled:
        case Front::Louvred:
            if (k.level > 1) { board(s, a, a, -t, x, h, 0); break; }
            frame(s);
            board({s.surface, s.tint * .9f}, a + edge, a + edge, -t + .003f, x - edge, h - edge, -.008f);
            if (kind == Front::Louvred && !k.level)
                for (float y = a + edge + .012f; y + .02f < h - edge; y += .034f) board(s, a + edge, y, -.008f, x - edge, y + .02f, -.001f);
            handle(iron, 0);
            break;
        case Front::Mirror:
        case Front::Glazed: {
            frame(s);
            // Seen from both sides; a mirror has the wood behind it.
            const float x0 = right ? -(x - edge) : a + edge, wide = x - a - 2 * edge, tall = h - a - 2 * edge;
            k.b.tint = glm::vec3(1);
            if (kind == Front::Mirror) {
                k.b.quad(Surface::Pane, {x0, a + edge, -.006f}, {1, 0, 0}, {0, 1, 0}, wide, tall);
                k.b.tint = s.tint * .8f;
                k.b.quad(s.surface, {x0 + wide, a + edge, -t + .002f}, {-1, 0, 0}, {0, 1, 0}, wide, tall);
            } else {
                k.b.quad(Surface::Glass, {x0, a + edge, -t * .5f}, {1, 0, 0}, {0, 1, 0}, wide, tall);
            }
            handle(iron, 0);
            break;
        }
        case Front::Cloth: {
            // Hung in folds.
            const int folds = k.level ? 1 : std::max(3, int(width / .07f));
            for (int i = 0; i < folds; ++i) {
                const float x0 = a + (x - a) * float(i) / float(folds), x1 = a + (x - a) * float(i + 1) / float(folds), z = k.level ? 0 : i % 2 ? -.014f : 0;
                board({s.surface, s.tint * (i % 2 ? .92f : 1.f)}, x0, a, z - .012f, x1, h, z);
            }
            break;
        }
        case Front::Fridge: {
            const float z = .055f;
            k.pad(s, {right ? -x : a, a, 0}, {right ? -a : x, h, z}, .014f);
            // The seal and the lining with its racks, seen when it stands open.
            const Stuff white{Surface::Board, {.62f, .62f, .59f}};
            board({Surface::Board, {.2f, .2f, .2f}}, a + .015f, a + .015f, -.01f, x - .015f, h - .015f, 0);
            for (float y = .1f; y + .12f < h && !k.level; y += .28f) board(white, a + .05f, y, -.075f, x - .05f, y + .06f, -.01f);
            if (!k.level) board(metal, x - .05f, std::max(.05f, grip - .16f), z, x - .025f, std::min(h - .03f, grip + .16f), z + .03f);
            break;
        }
        }
    });
}
void Workshop::door(float x, float y, float z, float width, float height, Front kind, Stuff s, bool right) {
    // Past a right angle, so it stands clear of what is inside.
    model.parts.push_back({front(width, height, kind, s, right), {right ? x + width : x, y, z}, Opens::Turns, right ? 1.85f : -1.85f, {}});
}
void Workshop::sliding(float x, float y, float z, float width, float height, Front kind, Stuff s, float by) {
    model.parts.push_back({front(width, height, kind, s, false), {x, y, z}, Opens::Slides, 0, {by, 0, 0}});
}
void Workshop::doors(float x, float y, float z, float width, float height, int count, Front kind, Stuff s) {
    const float each = width / float(count);
    for (int i = 0; i < count; ++i) door(x + each * float(i), y, z, each, height, kind, s, i % 2 == 1);
}
void Workshop::drawer(float x, float y, float z, float width, float height, float depth, Stuff s) {
    Library::Key key{DrawerPiece, mm(width), mm(height), mm(depth)};
    describe(key, s);
    const uint32_t shape = cut(key, [=](Bench& k) {
        using B = Builder;
        const float a = Gap, r = width - Gap, h = height - Gap, t = .012f, tall = h * .75f;
        k.board(s, {a, a, -Thick}, {r, h, 0});
        const Stuff in{Surface::Board, {.40f, .30f, .19f}};
        if (k.level < 2) {
            k.board(in, {a + .012f, .012f, -depth}, {a + .012f + t, tall, -Thick});
            k.board(in, {r - .012f - t, .012f, -depth}, {r - .012f, tall, -Thick});
            k.board(in, {a + .012f + t, .012f, -depth}, {r - .012f - t, tall, -depth + t});
            k.board(in, {a + .012f, .012f, -depth}, {r - .012f, .02f, -Thick}, B::Top | B::Bottom);
        }
        if (k.level) return;
        const float m = width * .5f, y = height * .55f, half = std::min(.05f, width * .15f);
        k.board(metal, {m - half, y, .018f}, {m + half, y + .01f, .026f});
        for (const float p : {m - half, m + half - .01f}) k.board(metal, {p, y, 0}, {p + .01f, y + .01f, .018f});
    });
    model.parts.push_back({shape, {x, y, z}, Opens::Slides, 0, {0, 0, depth * .72f}});
}

FurnitureModel furniture(Library& library, const FurnitureMake& m) {
    switch (m.type) {
    case FurnitureType::Bed:
    case FurnitureType::SingleBed: return bed(library, m);
    case FurnitureType::Wardrobe: return wardrobe(library, m);
    case FurnitureType::Desk: return desk(library, m);
    case FurnitureType::Sofa: return sofa(library, m);
    case FurnitureType::TvStand: return tvStand(library, m);
    case FurnitureType::Table: return table(library, m);
    case FurnitureType::Stove:
    case FurnitureType::Sink: return kitchenUnit(library, m);
    case FurnitureType::Fridge: return fridge(library, m);
    case FurnitureType::Toilet: return toilet(library, m);
    case FurnitureType::Basin: return basin(library, m);
    case FurnitureType::Shower: return shower(library, m);
    case FurnitureType::ShoeCabinet: return shoeCabinet(library, m);
    case FurnitureType::Counter: return counter(library, m);
    case FurnitureType::Shelf: return shelf(library, m);
    case FurnitureType::Workstation: return workstation(library, m);
    case FurnitureType::MeetingTable: return meetingTable(library, m);
    case FurnitureType::Stall: return stall(library, m);
    case FurnitureType::Urinal: return urinal(library, m);
    case FurnitureType::Bicycle: return bicycle(library, m);
    case FurnitureType::Clutter: return clutter(library, m);
    default: return {};
    }
}

namespace {
bool alongPlanX(const Furniture& i) { return i.facing == Side::Front || i.facing == Side::Back; }
uint64_t home(const Building& b, const Floor& f, const Furniture& i) {
    const int32_t h = f.rooms[size_t(i.room)].household;
    return h < 0 ? b.request.building : b.households[size_t(h)].seed;
}
// How far the wall behind it stands off, and whether a window is in it there.
struct Behind {
    int32_t gap = 0;
    bool window = false;
};
Behind behind(const Floor& f, const Furniture& i) {
    Behind out;
    const bool flat = alongPlanX(i), low = i.facing == Side::Back || i.facing == Side::Right; // Its back is on the low side.
    const int32_t back = flat ? (low ? i.box.y0 : i.box.y1) : (low ? i.box.x0 : i.box.x1);
    const int32_t from = flat ? i.box.x0 : i.box.y0, to = flat ? i.box.x1 : i.box.y1;
    int32_t least = INT32_MAX;
    for (size_t w = 0; w < f.walls.size(); ++w) {
        const Wall& k = f.walls[w];
        if (k.vertical() == flat || k.removed || k.open) continue;
        const int32_t line = flat ? k.y0 : k.x0, start = flat ? k.x0 : k.y0, end = flat ? k.x1 : k.y1;
        const int32_t off = (low ? back - line : line - back) - k.thickness / 2;
        if (off < 0 || off > ClearInset || end <= from || start >= to) continue;
        least = std::min(least, off);
        for (const Window& v : f.windows)
            if (v.wall == int32_t(w) && start + v.offset < to && start + v.offset + v.width > from) out.window = true;
    }
    if (least < INT32_MAX) out.gap = std::max(0, least - 15); // Skirting, dust and crooked walls.
    return out;
}
} // namespace

FurnitureMake furnitureMake(const Building& b, int32_t floor, int32_t index) {
    const Floor& f = b.floors[size_t(floor)];
    const Furniture& i = f.furniture[size_t(index)];
    const bool flat = alongPlanX(i);
    // By its place, not its number: what is added to a home later changes nothing else.
    const uint64_t place = det::child(uint64_t(i.type) + 64 * uint64_t(f.level + 64), i.box.x0, i.box.y0);
    return {i.type, flat ? i.box.width() : i.box.depth(), flat ? i.box.depth() : i.box.width(), f.rooms[size_t(i.room)].type,
            det::child(home(b, f, i), place), behind(f, i).window};
}
Frame furnitureFrame(const Building& b, int32_t floor, int32_t index) {
    const Floor& f = b.floors[size_t(floor)];
    const Furniture& i = f.furniture[size_t(index)];
    const int32_t gap = behind(f, i).gap;
    glm::vec2 at((i.box.x0 + i.box.x1) * .5f, (i.box.y0 + i.box.y1) * .5f), turn{1, 0};
    switch (i.facing) {
    case Side::Front: at.y = float(i.box.y1 + gap); break;
    case Side::Back: at.y = float(i.box.y0 - gap), turn = {-1, 0}; break;
    case Side::Right: at.x = float(i.box.x0 - gap), turn = {0, 1}; break;
    case Side::Left: at.x = float(i.box.x1 + gap), turn = {0, -1}; break;
    }
    return {{at.x * .001f, metres(f.elevation), -at.y * .001f}, turn};
}
Instance opened(const Building& b, int32_t floor, int32_t index, const FurniturePart& p, int32_t part, float open) {
    const Frame at = furnitureFrame(b, floor, index);
    Instance out;
    out.shape = p.shape;
    out.floor = floor;
    out.position = place(at, p.position + (p.opens == Opens::Slides ? p.slide * open : glm::vec3(0)));
    const float angle = p.opens == Opens::Turns ? p.turn * open : 0;
    out.turn = turned(at.turn, {std::cos(angle), std::sin(angle)});
    out.reach = p.opens == Opens::Not ? Reach : FrontReach;
    out.furniture = index;
    out.part = part;
    return out;
}
std::vector<Instance> furnish(Library& library, const Building& b, const Options& options, const Openness& openness) {
    std::vector<Instance> out;
    if (options.shell) return out;
    for (int32_t floor = std::max(0, options.firstFloor); floor < int32_t(b.floors.size()) && floor <= options.lastFloor; ++floor)
        for (int32_t k = 0; k < int32_t(b.floors[size_t(floor)].furniture.size()); ++k) {
            const FurnitureMake make = furnitureMake(b, floor, k);
            const FurnitureModel model = furniture(library, make);
            det::Rng rng(det::child(make.seed, 9));
            for (int32_t p = 0; p < int32_t(model.parts.size()); ++p) {
                // Old hinges and runners: now and then one does not shut.
                const float slack = rng.chance(1, 5) ? float(rng.range(10, 45)) * .001f : 0;
                const float open = openness ? openness(floor, k, p) : 0;
                out.push_back(opened(b, floor, k, model.parts[size_t(p)], p, std::max(slack, open)));
            }
        }
    return out;
}
float rummaged(const Building& b, int32_t floor, int32_t index, int32_t part) {
    det::Rng rng(det::child(furnitureMake(b, floor, index).seed, 11 + uint64_t(part)));
    return rng.chance(4, 5) ? float(rng.range(35, 100)) * .01f : 0;
}

} // namespace be::building::kit
