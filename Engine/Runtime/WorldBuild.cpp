#include "Runtime/WorldBuild.hpp"
#include "Runtime/District.hpp"
#include "Runtime/Lighting.hpp"
#include <algorithm>
#include <cmath>
#include <optional>
#include <stdexcept>

namespace be::world {
namespace {
namespace kit = building::kit;

std::optional<building::Request> request(const Plot& p) {
    building::Request r;
    switch (p.building) {
        case BuildingType::WalkUp: r.kind = building::Kind::WalkUp; break;
        case BuildingType::SelfBuilt: r.kind = building::Kind::SelfBuilt; break;
        case BuildingType::Shophouse: r.kind = building::Kind::Shophouse; break;
        case BuildingType::Tower: r.kind = building::Kind::Tower; break;
        case BuildingType::Office: r.kind = building::Kind::Office; break;
        default: return {};
    }
    static_assert(Front == building::bit(building::Side::Front) && Right == building::bit(building::Side::Right) &&
                  Back == building::bit(building::Side::Back) && Left == building::bit(building::Side::Left));
    r.plot = {p.width * 100, p.depth * 100, p.frontage, p.south};
    r.estate = p.block;
    r.building = p.seed;
    return r;
}

// Keep normal pages instanced, with their authored LODs. A single overlarge
// batch is cut at triangle boundaries. Re-index each page independently so
// even a large continuous patch can stream under a small upload limit.
void append(WorldTile& tile, WorldPage page, size_t budget, std::stop_token stop) {
    if (page.parts.empty()) return;
    if (page.bytes() <= budget) {
        tile.pages.push_back(std::move(page));
        return;
    }
    constexpr size_t triangle = 3 * (sizeof(Vertex) + sizeof(uint32_t));
    if (budget < triangle + sizeof(DrawRange)) throw std::length_error("Upload limit smaller than one triangle");
    WorldPage split;
    std::unordered_map<uint32_t, uint32_t> indices;
    for (auto part : page.parts) {
        if (stop.stop_requested()) return;
        const auto end = part.firstIndex + part.indexCount;
        auto index = part.firstIndex;
        part.lods = {};
        while (index < end) {
            if (split.bytes() + triangle + sizeof(DrawRange) > budget) {
                tile.pages.push_back(std::move(split));
                split = {};
                indices.clear();
            }
            part.firstIndex = uint32_t(split.indices.size());
            const size_t count = (budget - split.bytes() - sizeof(DrawRange)) / triangle;
            part.indexCount = uint32_t(std::min<size_t>((end - index) / 3, count) * 3);
            split.parts.push_back(part);
            for (uint32_t n = 0; n < part.indexCount; ++n) {
                const uint32_t original = page.indices[index++];
                auto [it, fresh] = indices.try_emplace(original, uint32_t(split.vertices.size()));
                if (fresh) split.vertices.push_back(page.vertices[original]);
                split.indices.push_back(it->second);
            }
        }
    }
    if (!split.parts.empty()) tile.pages.push_back(std::move(split));
}

struct Houses {
    kit::Library library;
    std::vector<RoomLight> lights;
    bool lit{};
    unsigned partitions{};
    physics::WallMaterial partitionMaterial{};
    struct House { kit::Frame frame; std::vector<kit::Instance> pieces; };
    std::vector<House> houses;

    void add(const mesh::Placement& plot, const mesh::TileMesh& terrain, bool inside, WorldTile& result, const play::Changes& changes) {
        if (plot.plot.building == BuildingType::None) return;
        const auto req = request(plot.plot);
        if (req) {
            auto b = building::generate(*req);
            if (!b.empty()) {
                auto corner = plot.corner;
                corner.y += kit::metres(kit::plinth(b));
                const kit::Frame frame{corner,plot.turn};
                // The kit authors hinged leaves open. Only shut leaves
                // receive the closing rotation, before cooking collision.
                auto pieces = inside && result.district
                    ? play::populate(*result.district,changes,library,b,frame,terrain)
                    : kit::assemble(library,b,{.shell = !inside});
                if (inside && result.walls.size() < partitions) {
                    const auto parts = building::components(b);
                    std::vector<bool> replaced(parts.size());
                    for (size_t i = 0; i < parts.size() && result.walls.size() < partitions; ++i) {
                        const auto& c = parts[i];
                        if (c.part != building::Part::Partition) continue;
                        const auto& floor = b.floors[size_t(c.floor)];
                        const auto& wall = floor.walls[size_t(c.source)];
                        // Keep door and window geometry, facades and their matching collision intact.
                        const auto opening = [&](const auto& x) { return x.wall == c.source; };
                        if (floor.facade(wall) || wall.length() < 1000 ||
                            std::ranges::any_of(floor.doors, opening) || std::ranges::any_of(floor.windows, opening)) continue;
                        physics::WallSpec s;
                        s.preset(partitionMaterial);
                        s.key = {plot.plot.seed, c.floor, c.source};
                        s.size = {kit::metres(wall.length()), kit::metres(c.top-c.bottom), kit::metres(wall.thickness)};
                        s.base.position = kit::place(frame, {kit::metres((wall.x0+wall.x1)/2), kit::metres(c.bottom),
                                                            -kit::metres((wall.y0+wall.y1)/2)});
                        s.base.rotation = glm::angleAxis(plot.yaw + (wall.vertical() ? glm::half_pi<float>() : 0.f), glm::vec3(0,1,0));
                        result.walls.push_back(s);
                        replaced[i] = true;
                    }
                    std::erase_if(pieces, [&](const auto& p) {
                        return p.component >= 0 && size_t(p.component) < replaced.size() && replaced[size_t(p.component)];
                    });
                }
                if (inside && lit) {
                    auto rooms = lighting(b,frame,result.district.get());
                    if (!rooms.empty()) lights.push_back(std::move(rooms));
                }
                houses.push_back({frame,std::move(pieces)});
                ++result.buildings;
                result.interiors += inside;
                return;
            }
        }
        if (plot.plot.width < 30 || plot.plot.depth < 30) return;
        const auto block = kit::mass(library, {plot.plot.width * 100, plot.plot.depth * 100, 2});
        houses.push_back({{plot.centre, plot.turn}, {block}});
        ++result.buildings;
    }
};

} // namespace

TileBuilder::TileBuilder(const WorldOptions& o) : seed_(o.seed), materials_(o.materials), pageBytes_(o.uploadBytes), partitions_(o.partitionsPerTile), material_(o.partitionMaterial), interactive_(o.interactive), lighting_(o.roomLighting && o.renderPages), render_(o.renderPages) {}
WorldTile TileBuilder::build(WorldRequest req, std::stop_token stop, const play::Changes& changes) {
    if (req.tile.level < 0 || req.tile.level >= mesh::Levels) throw std::invalid_argument("Unknown tile level");
    const auto c = req.tile.origin();
    if (!generator_ || std::abs(int64_t(c.x) - base_.x) > 256 || std::abs(int64_t(c.z) - base_.z) > 256) {
        mesher_.reset();
        generator_ = std::make_unique<Generator>(seed_);
        mesher_ = std::make_unique<mesh::Mesher>(*generator_);
        base_ = c;
    }
    if (stop.stop_requested()) return {};
    auto terrain = mesher_->build(req.tile);
    if (stop.stop_requested()) return {};
    WorldTile result;
    if (interactive_ && req.collision) {
        result.district = std::make_shared<play::District>();
        result.district->chunk = c;
        play::streets(*result.district,terrain);
    }
    std::vector<glm::vec3> points;
    std::vector<uint32_t> solid;
    std::vector<character::CollisionModel> models;
    std::vector<character::Placement> places;
    WorldPage ground;
    if (req.collision) {
        points.reserve(terrain.vertices.size());
        for (const auto& v : terrain.vertices) points.push_back(v.position);
    }
    for (const auto& r : terrain.ranges) {
        DrawRange d{};
        d.firstIndex = r.firstIndex;
        d.indexCount = r.indexCount;
        d.material = materials_.ground[size_t(r.surface)];
        d.center = r.centre;
        d.radius = r.radius;
        d.originHeight.w = -1;
        d.placement = {1, 0};
        d.drawDistance = 100000;
        if (render_) ground.parts.push_back(d);
        if (req.collision && r.solid) {
            const auto start = terrain.indices.begin() + r.firstIndex;
            solid.insert(solid.end(), start, start + r.indexCount);
        }
    }
    if (req.collision) {
        models.push_back({points, solid});
        places.push_back({});
    }
    ground.vertices = std::move(terrain.vertices);
    ground.indices = std::move(terrain.indices);
    if (render_) append(result, std::move(ground), pageBytes_, stop);
    Houses block;
    block.lit = lighting_;
    block.partitionMaterial = material_;
    if (req.collision) block.partitions = partitions_;
    for (const auto& plot : terrain.plots) {
        if (stop.stop_requested()) return {};
        block.add(plot, terrain, req.interiors, result, changes);
    }
    // Shared kit geometry, one placement per occurrence, including collision.
    const auto& shapes = block.library.shapes();
    std::vector<std::vector<std::pair<kit::Frame, const kit::Instance*>>> uses(shapes.size());
    for (const auto& house : block.houses)
        for (const auto& i : house.pieces) uses[i.shape].emplace_back(house.frame, &i);
    WorldPage page;
    for (size_t k = 0; k < shapes.size(); ++k) {
        if (stop.stop_requested()) return {};
        const auto& shape = shapes[k];
        if (uses[k].empty()) continue;
        if (req.collision && !shape.solid.empty()) {
            models.push_back({shape.points, shape.solid});
            for (const auto& [frame, instance] : uses[k]) {
                const auto turn = kit::turned(frame.turn, instance->turn);
                places.push_back({uint32_t(models.size() - 1), kit::place(frame, instance->position), std::atan2(turn.y, turn.x)});
            }
        }
        if (!render_) continue;
        const auto cost = shape.vertices.size() * sizeof(Vertex) + (shape.indices.size() + shape.lodIndices.size()) * sizeof(uint32_t)
                        + shape.ranges.size() * uses[k].size() * sizeof(DrawRange);
        if (page.bytes() + cost > pageBytes_) {
            append(result, std::move(page), pageBytes_, stop);
            page = {};
        }
        const auto base = uint32_t(page.vertices.size()), first = uint32_t(page.indices.size()), lod = uint32_t(page.lodIndices.size());
        page.vertices.insert(page.vertices.end(), shape.vertices.begin(), shape.vertices.end());
        for (auto i : shape.indices) page.indices.push_back(i + base);
        for (auto i : shape.lodIndices) page.lodIndices.push_back(i + base);
        for (const auto& [frame, instance] : uses[k]) {
            for (const auto& r : shape.ranges)
                page.parts.push_back(kit::draw(frame, *instance, r, first + r.firstIndex, lod, materials_.buildings[size_t(r.surface)]));
        }
    }
    append(result, std::move(page), pageBytes_, stop);
    if (stop.stop_requested()) return {};
    WorldPage lightPage;
    for (auto& light : block.lights) {
        const auto cost = light.words.size() * sizeof(uint32_t) + 64;
        if (cost > pageBytes_) continue; // Optional detail under a very small upload budget.
        if (lightPage.bytes() + cost > pageBytes_) {
            result.pages.push_back(std::move(lightPage));
            lightPage = {};
        }
        lightPage.rooms.push_back(std::move(light));
    }
    if (!lightPage.rooms.empty()) result.pages.push_back(std::move(lightPage));
    // Exact triangles keep the street/threshold boundary identical to rendering.
    if (req.collision) result.collision = character::Collision::cook(models, places, 0);
    return result;
}
} // namespace be::world
