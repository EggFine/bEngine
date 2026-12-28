#include "Runtime/WorldRenderer.hpp"
#include "Renderer/Renderer.hpp"

namespace be {
namespace {
class LightingPage final : public ResidentPage {
    Renderer& renderer_;
    std::vector<RoomLight> lights_;
    std::vector<uint32_t> visible_;
    void retire() {
        for (auto id : visible_) renderer_.removeRooms(id);
        visible_.clear();
    }
public:
    LightingPage(Renderer& r, const WorldPage& p) : renderer_(r), lights_(p.rooms) {}
    void place(glm::vec3 offset) override {
        std::vector<uint32_t> next;
        next.reserve(lights_.size());
        try {
            for (auto light : lights_) {
                light.origin += offset;
                next.push_back(renderer_.addRooms(light));
            }
        } catch (...) {
            for (auto id : next) renderer_.removeRooms(id);
            throw;
        }
        retire();
        visible_ = std::move(next);
    }
    ~LightingPage() override { retire(); }
};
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
    if (!page.rooms.empty()) return std::make_unique<LightingPage>(renderer_, page);
    return std::make_unique<Page>(renderer_, page);
}
size_t WorldRenderer::availableBytes() const {
    const auto memory = renderer_.memoryUse();
    if (!memory.budgetBytes) return SIZE_MAX;
    return memory.usedBytes < memory.budgetBytes ? size_t(memory.budgetBytes - memory.usedBytes) : 0;
}
} // namespace be
