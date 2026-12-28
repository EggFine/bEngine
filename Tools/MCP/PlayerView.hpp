#pragma once
#include "Runtime/PlayerControl.hpp"
#include "Renderer/Layer3D.hpp"

namespace be::mcp {
// A CPU display backed by the same resident world pages as the Vulkan view.
class PlayerView final : public WorldDisplay {
    struct Page;
    std::vector<Page*> pages_;
    LayerBuffer buffer_;
    Mesh colors_;
public:
    WorldOptions configure(WorldOptions options);
    std::unique_ptr<ResidentPage> upload(const WorldPage& page) override;
    std::string capture(WorldRuntime&,const play::PlayerControl&);
};
} // namespace be::mcp
