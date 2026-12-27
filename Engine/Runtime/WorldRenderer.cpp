#include "Runtime/WorldRenderer.hpp"
#include "Renderer/Renderer.hpp"

namespace be {
namespace {
class Page final : public ResidentPage {
    Renderer& renderer_;
    std::vector<DrawRange> local_;
    GeometryPlace geometry_;
    std::optional<uint32_t> chunk_;
public:
    Page(Renderer& renderer, const WorldPage& page)
        : renderer_(renderer), local_(page.parts),
          geometry_(renderer.addGeometry({page.vertices, page.indices, page.lodIndices})) {
        for (auto& part : local_) part = geometry_.place(part);
    }
    void place(glm::vec3 offset) override {
        auto draws = local_;
        for (auto& draw : draws) {
            draw.center += offset;
            draw.originHeight += glm::vec4(offset, 0);
        }
        const auto next = renderer_.addChunk(draws);
        if (chunk_) renderer_.removeChunk(*chunk_);
        chunk_ = next;
    }
    ~Page() override {
        if (chunk_) renderer_.removeChunk(*chunk_);
        renderer_.removeGeometry(geometry_.id);
    }
};
} // namespace

std::unique_ptr<ResidentPage> WorldRenderer::upload(const WorldPage& page) {
    return std::make_unique<Page>(renderer_, page);
}
size_t WorldRenderer::availableBytes() const {
    const auto memory = renderer_.memoryUse();
    if (!memory.budgetBytes) return SIZE_MAX;
    return memory.usedBytes < memory.budgetBytes ? size_t(memory.budgetBytes - memory.usedBytes) : 0;
}
} // namespace be
