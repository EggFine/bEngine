#include "Modules/BuildingKit/Builder.hpp"

#include <stdexcept>

namespace be::building::kit {

const char* name(Surface s) {
    static constexpr const char* names[Surfaces] = {
        "facade",       "plinth", "concrete",  "plaster",    "tile",    "stair_wall", "ceiling", "roof",    "floor_main",
        "floor_wet",    "floor_stair", "window_frame", "glass", "door_wood", "door_steel", "shutter", "railing", "handrail", "pane",
        "grille",       "appliance", "awning", "pipe", "signboard", "steel", "collector",
        "timber",       "board", "cloth", "ceramic", "stain", "car_paint", "car_glass", "rubber", "textile", "creeper"};
    return int(s) < Surfaces ? names[int(s)] : "?";
}

uint32_t Library::shape(const Key& key, const std::function<void(Builder&)>& make) {
    const auto [it, fresh] = index_.try_emplace(key, uint32_t(shapes_.size()));
    if (fresh) {
        Builder builder;
        make(builder);
        shapes_.push_back(builder.finish());
    }
    return it->second;
}

void Library::release(size_t first) {
    for (size_t k = first; k < shapes_.size(); ++k) {
        Shape& s = shapes_[k];
        std::vector<Vertex>().swap(s.vertices);
        std::vector<uint32_t>().swap(s.indices);
        std::vector<uint32_t>().swap(s.lodIndices);
        s.released = true;
    }
}

void Batch::append(const Shape& shape) {
    if (shape.released) throw std::logic_error("A building shape was batched after its release");
    const auto base = uint32_t(vertices.size());
    firstIndex.push_back(uint32_t(indices.size()));
    firstLodIndex.push_back(uint32_t(lodIndices.size()));
    vertices.insert(vertices.end(), shape.vertices.begin(), shape.vertices.end());
    for (const uint32_t i : shape.indices) indices.push_back(base + i);
    for (const uint32_t i : shape.lodIndices) lodIndices.push_back(base + i);
}

Batch batch(const Library& library, size_t first) {
    Batch out;
    const auto& shapes = library.shapes();
    for (size_t k = first; k < shapes.size(); ++k) out.append(shapes[k]);
    return out;
}

glm::vec2 turned(glm::vec2 a, glm::vec2 b) { return {a.x * b.x - a.y * b.y, a.y * b.x + a.x * b.y}; }
glm::vec3 rotate(glm::vec2 t, glm::vec3 v) { return {v.x * t.x + v.z * t.y, v.y, v.z * t.x - v.x * t.y}; }
glm::vec3 place(const Frame& f, glm::vec3 local) { return f.origin + rotate(f.turn, local); }

DrawRange draw(const Frame& frame, const Instance& i, const Range& r, uint32_t firstIndex, uint32_t material) {
    DrawRange d{};
    const Frame at{place(frame, i.position), turned(frame.turn, i.turn)};
    d.firstIndex = firstIndex;
    d.indexCount = r.indexCount;
    d.material = material;
    d.center = place(at, r.centre);
    d.radius = r.radius;
    d.originHeight = glm::vec4(at.origin, -std::max(.001f, r.height)); // Negative: placed geometry.
    d.placement = at.turn;
    d.drawDistance = i.reach;
    d.skipShadow = r.surface == Surface::Glass || r.surface == Surface::CarGlass;
    return d;
}

DrawRange draw(const Frame& frame, const Instance& i, const Range& r, uint32_t firstIndex, uint32_t firstLodIndex, uint32_t material) {
    DrawRange d = draw(frame, i, r, firstIndex, material);
    for (size_t k = 0; k < r.lods.size(); ++k)
        if (r.lods[k].indexCount) d.lods[k] = {firstLodIndex + r.lods[k].firstIndex, r.lods[k].indexCount, r.lods[k].error};
    return d;
}

} // namespace be::building::kit
