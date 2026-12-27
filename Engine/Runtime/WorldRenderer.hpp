#pragma once
#include "Runtime/WorldRuntime.hpp"

namespace be {
class Renderer;
// Construct after the renderer and before the runtime. As with addChunk,
// keep the material scene alive until all outstanding pages have retired.
class WorldRenderer final : public WorldDisplay {
public:
    explicit WorldRenderer(Renderer& renderer) : renderer_(renderer) {}
    std::unique_ptr<ResidentPage> upload(const WorldPage&) override;
    size_t availableBytes() const override;
private:
    Renderer& renderer_;
};
} // namespace be
