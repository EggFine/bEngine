#pragma once
#include "Runtime/WorldRuntime.hpp"

namespace town {
using namespace be;
inline uint32_t addMaterial(Mesh& mesh,glm::vec3 color) {
    Material m;
    m.base = {color, 1};
    m.metallic = 0;
    m.doubleSided = true;
    mesh.materials.push_back(m);
    return uint32_t(mesh.materials.size() - 1);
}
inline Mesh palette(WorldMaterials& slots) {
    Mesh mesh;
    const auto add = [&](glm::vec3 color) { return addMaterial(mesh,color); };
    using S = world::mesh::Surface;
    using B = building::kit::Surface;
    slots.ground.fill(add({.32f,.35f,.30f}));
    for (auto s : {S::Grass, S::Field, S::Orchard, S::Jungle, S::Paddy}) slots.ground[size_t(s)] = add({.21f,.35f,.14f});
    slots.ground[size_t(S::Asphalt)] = add({.1f,.11f,.12f});
    slots.ground[size_t(S::Lane)] = add({.23f,.22f,.2f});
    slots.ground[size_t(S::Water)] = add({.04f,.21f,.25f});
    slots.buildings.fill(add({.68f,.62f,.51f}));
    slots.buildings[size_t(B::Plinth)] = add({.32f,.31f,.28f});
    slots.buildings[size_t(B::Concrete)] = add({.48f,.46f,.43f});
    slots.buildings[size_t(B::Roof)] = add({.34f,.19f,.12f});
    const auto metal = add({.12f,.16f,.18f});
    for (auto s : {B::WindowFrame, B::Railing, B::Grille, B::Steel, B::DoorSteel, B::Handrail})
        slots.buildings[size_t(s)] = metal;
    slots.buildings[size_t(B::Shutter)] = add({.21f,.32f,.31f});
    slots.buildings[size_t(B::Awning)] = add({.69f,.19f,.09f});
    slots.buildings[size_t(B::Creeper)] = add({.18f,.34f,.11f});
    slots.buildings[size_t(B::Rubber)] = add({.04f,.04f,.04f});
    slots.buildings[size_t(B::Stain)] = add({.21f,.16f,.13f});
    mesh.materials.back().alpha = AlphaMode::Blend;
    slots.buildings[size_t(B::Pane)] = add({.09f,.16f,.2f});
    slots.buildings[size_t(B::DoorWood)] = add({.40f,.21f,.09f});
    slots.buildings[size_t(B::Glass)] = add({.5f,.8f,.95f});
    mesh.materials.back().base.a = .24f;
    mesh.materials.back().alpha = AlphaMode::Blend;
    return mesh;
}
} // namespace town
