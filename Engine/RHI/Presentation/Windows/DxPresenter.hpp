#pragma once
// Windows-only, included after the Streamline API headers.
#include "RHI/Presentation/PresentationSession.hpp"

namespace be::vulkan {

struct GenerationApi {
    PFun_slUpgradeInterface* upgrade{};
    PFun_slSetD3DDevice* setDevice{};
    PFun_slSetTagForFrame* tag{};
    PFun_slEvaluateFeature* evaluate{};
    PFun_slGetFeatureFunction* feature{};
};

class DxPresenter {
public:
    DxPresenter(Context&,Window&,GenerationApi,const std::filesystem::path&);
    ~DxPresenter();
    void create(vk::Extent2D output,vk::Extent2D render,DisplayOutput encoding,sl::DLSSGOptions&,bool amdScale,bool amdFG);
    uint64_t generated() const;
    void present();
    void idle();
    void reset();
    void transfer(vk::CommandBuffer,uint32_t,const FrameResources&,bool interpolate,bool resume);
    void submit(uint32_t,vk::CommandBuffer,vk::Fence,sl::FrameToken*,sl::ViewportHandle&,bool sr,bool capture);
    void save(const char* path);
    void reload(const std::filesystem::path&);
private:
    struct Data;
    std::unique_ptr<Data> d;
};
}
