#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#define PLATFORM_WINDOWS
#include "RHI/Presentation/Windows/FidelityFX.hpp"
#include <api/include/ffx_api_loader.h>
#include <api/include/dx12/ffx_api_dx12.h>
#include <upscalers/include/ffx_upscale.h>
#include <framegeneration/include/ffx_framegeneration.h>
#include <framegeneration/include/dx12/ffx_api_framegeneration_dx12.h>
#include <mutex>
#include <atomic>
#include <cstring>

namespace be::presentation {
namespace {
void checkFsr(ffxReturnCode_t r,const char* operation){
    if(r!=FFX_API_RETURN_OK)throw std::runtime_error(std::string(operation)+" returned FSR status "+std::to_string(r));
}
FfxApiResource read(ID3D12Resource* src){
    return ffxApiGetResourceDX12(src,FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ);
}
template<typename Dispatch>
void inputs(Dispatch& desc,ID3D12GraphicsCommandList* list,const FsrInput& params,FfxApiDimensions2D render,
            ID3D12Resource* depth,ID3D12Resource* velocity){
    desc.commandList=list;
    desc.renderSize=render;
    desc.depth=read(depth);desc.motionVectors=read(velocity);
    desc.jitterOffset={params.jitter.x,params.jitter.y};
    desc.motionVectorScale={1,1};
    desc.frameTimeDelta=params.dt;desc.reset=params.reset;
    desc.cameraNear=params.nearPlane;desc.cameraFar=params.farPlane;
    desc.cameraFovAngleVertical=params.fov;desc.viewSpaceToMetersFactor=1;
}
}
struct FidelityFX::Impl {
    ffxFunctions api{};
    HMODULE loader{};
    ffxContext upscale{},generation{},chain{};
    IDXGISwapChain4* swap{};
    FfxApiDimensions2D display{},render{};
    std::mutex lock;
    uint64_t id{};
    bool playing{};
    std::atomic_uint64_t interpolated{};
    std::atomic_uint32_t error{};
    static ffxReturnCode_t interpolate(ffxDispatchDescFrameGeneration* desc,void* data){
        auto& x=*static_cast<Impl*>(data);
        std::scoped_lock guard(x.lock);
        const auto result=x.api.Dispatch(&x.generation,&desc->header);
        if(result==FFX_API_RETURN_OK)x.interpolated+=desc->numGeneratedFrames;
        else x.error=result;
        return result;
    }
    ~Impl(){
        if(generation)api.DestroyContext(&generation,nullptr);
        if(upscale)api.DestroyContext(&upscale,nullptr);
        if(chain)api.DestroyContext(&chain,nullptr);
        if(loader)FreeLibrary(loader);
    }
};

FidelityFX::FidelityFX(const std::filesystem::path& path):impl(std::make_unique<Impl>()){
    auto& x=*impl;
    x.loader=LoadLibraryExW((path/"amd_fidelityfx_loader_dx12.dll").c_str(),nullptr,
                            LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    if(!x.loader)throw std::runtime_error("Cannot load AMD FidelityFX runtime");
    ffxLoadFunctions(&x.api,x.loader);
    if(!x.api.CreateContext||!x.api.Dispatch||!x.api.Configure||!x.api.DestroyContext||!x.api.Query)
        throw std::runtime_error("Incomplete FidelityFX API");
}
FidelityFX::~FidelityFX()=default;
void FidelityFX::create(ID3D12Device* device,UINT w,UINT h,UINT rw,UINT rh,DXGI_FORMAT format,bool hdr,bool upscale,bool generation,bool reverseDepth){
    auto& x=*impl;
    x.display={w,h};x.render={rw,rh};
    ffxCreateBackendDX12Desc backend{};
    backend.header.type=FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12;
    backend.device=device;
    if(upscale){
        ffxCreateContextDescUpscaleVersion version{};
        version.header.type=FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE_VERSION;
        version.version=FFX_UPSCALER_VERSION;
        backend.header.pNext=&version.header;
        ffxCreateContextDescUpscale desc{};
        desc.header={FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE,&backend.header};
        desc.maxRenderSize=x.render;desc.maxUpscaleSize=x.display;
        desc.flags=FFX_UPSCALE_ENABLE_HIGH_DYNAMIC_RANGE|FFX_UPSCALE_ENABLE_AUTO_EXPOSURE;
        if(reverseDepth)desc.flags|=FFX_UPSCALE_ENABLE_DEPTH_INVERTED;
        checkFsr(x.api.CreateContext(&x.upscale,&desc.header,nullptr),"Create FSR upscaler");
    }
    if(generation){
        ffxCreateContextDescFrameGenerationVersion version{};
        version.header.type=FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION_VERSION;
        version.version=FFX_FRAMEGENERATION_VERSION;
        backend.header.pNext=&version.header;
        ffxCreateContextDescFrameGeneration desc{};
        desc.header={FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION,&backend.header};
        desc.displaySize=x.display;desc.maxRenderSize=x.render;
        desc.backBufferFormat=ffxApiGetSurfaceFormatDX12(format);
        desc.flags=hdr?FFX_FRAMEGENERATION_ENABLE_HIGH_DYNAMIC_RANGE:0;
        if(reverseDepth)desc.flags|=FFX_FRAMEGENERATION_ENABLE_DEPTH_INVERTED;
        checkFsr(x.api.CreateContext(&x.generation,&desc.header,nullptr),"Create FSR frame generation");
    }
}
void FidelityFX::swapchain(HWND hwnd,IDXGIFactory* factory,ID3D12CommandQueue* queue,
                           DXGI_SWAP_CHAIN_DESC1& desc,IDXGISwapChain4** swap){
    auto& x=*impl;
    ffxCreateContextDescFrameGenerationSwapChainVersionDX12 version{};
    version.header.type=FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_VERSION_DX12;
    version.version=FFX_FRAMEGENERATION_SWAPCHAIN_DX12_VERSION;
    ffxCreateContextDescFrameGenerationSwapChainForHwndDX12 info{};
    info.header={FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_FOR_HWND_DX12,&version.header};
    DXGI_SWAP_CHAIN_FULLSCREEN_DESC full{};full.Windowed=TRUE;
    info.swapchain=swap;info.hwnd=hwnd;info.desc=&desc;info.fullscreenDesc=&full;
    info.dxgiFactory=factory;info.gameQueue=queue;
    checkFsr(x.api.CreateContext(&x.chain,&info.header,nullptr),"Create FSR swapchain");
    x.swap=*swap;
}
void FidelityFX::upscale(ID3D12GraphicsCommandList* cmd,const FsrInput& params,ID3D12Resource* color,
                         ID3D12Resource* depth,ID3D12Resource* mv,ID3D12Resource* output){
    auto& x=*impl;
    ffxDispatchDescUpscale desc{};
    desc.header.type=FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
    inputs(desc,cmd,params,x.render,depth,mv);
    desc.color=read(color);desc.upscaleSize=x.display;
    desc.output=ffxApiGetResourceDX12(output,FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
    desc.preExposure=1.f;
    checkFsr(x.api.Dispatch(&x.upscale,&desc.header),"Dispatch FSR upscaler");
}
void FidelityFX::prepare(ID3D12GraphicsCommandList* cmd,const FsrInput& params,ID3D12Resource* depth,
                         ID3D12Resource* mv,ID3D12Resource* overlay){
    auto& x=*impl;
    std::scoped_lock guard(x.lock);
    checkFsr(x.error.load(),"Interpolate FSR frames");
    ffxConfigureDescFrameGeneration cfg{};
    cfg.header.type=FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
    cfg.swapChain=x.swap;cfg.frameGenerationCallback=Impl::interpolate;
    cfg.frameGenerationCallbackUserContext=&x;cfg.frameGenerationEnabled=true;
    cfg.generationRect={0,0,int(x.display.width),int(x.display.height)};
    cfg.frameID=++x.id;
    checkFsr(x.api.Configure(&x.generation,&cfg.header),"Configure FSR frame generation");
    x.playing=true;
    // Frame generation sees only the scene. Compose the latest UI after interpolation.
    ffxConfigureDescFrameGenerationSwapChainRegisterUiResourceDX12 ui{};
    ui.header.type=FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_REGISTERUIRESOURCE_DX12;
    ui.uiResource=read(overlay);
    ui.flags=FFX_FRAMEGENERATION_UI_COMPOSITION_FLAG_USE_PREMUL_ALPHA |
             FFX_FRAMEGENERATION_UI_COMPOSITION_FLAG_ENABLE_INTERNAL_UI_DOUBLE_BUFFERING;
    checkFsr(x.api.Configure(&x.chain,&ui.header),"Register FSR gameplay UI");
    ffxDispatchDescFrameGenerationPrepareV2 desc{};
    desc.header.type=FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE_V2;
    inputs(desc,cmd,params,x.render,depth,mv);
    desc.frameID=x.id;
    const auto& m=params.inverseView;
    const auto forward=-m[2];
    std::memcpy(desc.cameraPosition,&m[3],12);
    std::memcpy(desc.cameraRight,&m[0],12);
    std::memcpy(desc.cameraUp,&m[1],12);
    std::memcpy(desc.cameraForward,&forward,12);
    checkFsr(x.api.Dispatch(&x.generation,&desc.header),"Prepare FSR frame");
}
void FidelityFX::pause(){
    auto& x=*impl;
    if(!x.playing)return;
    drain();
    std::scoped_lock guard(x.lock);
    ffxConfigureDescFrameGeneration cfg{};
    cfg.header.type=FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
    cfg.swapChain=x.swap;
    cfg.frameID=++x.id;
    checkFsr(x.api.Configure(&x.generation,&cfg.header),"Pause FSR for native UI");
    ffxConfigureDescFrameGenerationSwapChainRegisterUiResourceDX12 ui{};
    ui.header.type=FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_REGISTERUIRESOURCE_DX12;
    checkFsr(x.api.Configure(&x.chain,&ui.header),"Clear FSR HUD");
    x.playing=false;
}
void FidelityFX::drain(){
    auto& x=*impl;
    if(!x.chain)return;
    ffxDispatchDescFrameGenerationSwapChainWaitForPresentsDX12 wait{};
    wait.header.type=FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_WAIT_FOR_PRESENTS_DX12;
    checkFsr(x.api.Dispatch(&x.chain,&wait.header),"Wait for FSR frames");
}
uint64_t FidelityFX::generated() const {return impl->interpolated.load();}
}
