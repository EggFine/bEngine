#pragma once
#include "Runtime/Prefab.hpp"
#include "Runtime/WorldRenderer.hpp"

namespace be::play {
// Live box and material preview in a Vulkan material scene. The view
// owns its GPU resources and must be released before the renderer.
class PrefabView {
    struct Batch;
    std::unique_ptr<Batch> batch_;
    Renderer& renderer_;
public:
    explicit PrefabView(Renderer&);
    ~PrefabView();
    bool refresh(const AssetHandle<Prefab>&,glm::vec3 origin);
    void lights(std::vector<PointLight>&) const;
};
} // namespace be::play
