#pragma once
#include "Scene/EntityPhysics.hpp"
#include <optional>

namespace be::play {
struct Surface {
    std::string name = "Clay";
    glm::vec3 color{.72f,.51f,.32f};
    float roughness = .7f, metallic = 0, emission = 0;
};
struct Part {
    std::string name = "Box";
    int parent = -1;
    scene::Transform transform;
    unsigned material = 0;
    std::string mesh, sound;
    float intensity = 0, radius = 6;
    int body = -1; // No collider, or a physics::Motion. Root boxes only.
    bool visible = true;
};
struct Appearance { Surface material; std::string name; bool visible; };
struct Prefab {
    std::vector<Surface> materials;
    std::vector<Part> parts;
    void validate() const;
    std::string text() const;
    static Prefab parse(std::string_view);
    // An empty mount owns the instance. Replacing its children keeps this id.
    std::vector<scene::Entity> instantiate(scene::Registry&, AssetManager&, scene::Entity mount,
                                          const std::shared_ptr<physics::World>& = {}) const;
};
// Editor and headless playtests use identical box proxies. Asset references
// are never resolved and all simulation state belongs to this preview.
struct PrefabPreview {
    std::shared_ptr<physics::World> world = std::make_shared<physics::World>();
    scene::Registry scene;
    std::vector<scene::Entity> nodes;
    PrefabPreview(const Prefab&, AssetManager&);
};
void registerPrefabs(AssetManager&);
// Owner must clear before the registry is destroyed or the instance discarded.
class Instance {
    std::shared_ptr<const Prefab> source_;
    std::vector<scene::Entity> nodes_;
public:
    bool refresh(scene::Registry&, AssetManager&, scene::Entity mount, const AssetHandle<Prefab>&,
                 const std::shared_ptr<physics::World>& = {});
    void clear(scene::Registry&);
    const auto& nodes() const { return nodes_; }
};
} // namespace be::play
