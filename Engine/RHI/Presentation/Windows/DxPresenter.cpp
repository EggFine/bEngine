// Bridge Vulkan render targets to DXGI for external presentation.
// All handoff copies are GPU-local, on the adapter chosen by the Vulkan renderer.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <wrl/client.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <SDL3/SDL.h>
#include <sl.h>
#include <sl_dlss_g.h>
#include <sl_pcl.h>
#include "RHI/Presentation/Windows/DxPresenter.hpp"
#include "RHI/Presentation/Windows/FidelityFX.hpp"
#include "RHI/Vulkan/Swapchain.hpp"
#include <vulkan/vulkan_win32.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <stdexcept>

#include "Renderer/Daylight.hpp"
#include "RHI/Presentation/DisplayFrame.hpp"

namespace be::vulkan {
using be::presentation::FidelityFX;
using be::presentation::FsrInput;
namespace {
using Microsoft::WRL::ComPtr;
using State = D3D12_RESOURCE_STATES;
constexpr State common=D3D12_RESOURCE_STATE_COMMON;
constexpr State readable=D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
constexpr State uav=D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
constexpr State target=D3D12_RESOURCE_STATE_RENDER_TARGET;
constexpr UINT buffers=3;
enum Plane : size_t { Color, Depth, Velocity, UI, PlaneCount };
void hr(HRESULT result,const char* name){
    if(FAILED(result))throw std::runtime_error(std::string(name)+" failed: "+std::to_string(uint32_t(result)));
}
void sdk(sl::Result result,const char* name){
    if(result!=sl::Result::eOk)throw std::runtime_error(std::string(name)+" failed: SL "+std::to_string(int(result)));
}
struct SharedHandle {
    HANDLE value{};
    SharedHandle(ID3D12Device* dev,ID3D12DeviceChild* obj){
        hr(dev->CreateSharedHandle(obj,nullptr,GENERIC_ALL,nullptr,&value),"CreateSharedHandle");
    }
    ~SharedHandle(){if(value)CloseHandle(value);}
};
std::vector<char> loadDxil(const std::filesystem::path& path){
    std::ifstream f(path,std::ios::binary);
    std::vector<char> bytes(std::istreambuf_iterator<char>{f},{});
    if(bytes.size()<32||std::memcmp(bytes.data(),"DXBC",4))throw std::runtime_error("Invalid DXIL "+path.filename().string());
    return bytes;
}
struct Post {
    glm::mat4 clip;
    glm::vec4 render,output,flags,custom;
};
static_assert(sizeof(Post)==128);
struct Texture {
    ComPtr<ID3D12Resource> resource;
    State state=common;
    void move(ID3D12GraphicsCommandList* cmd,State next){
        if(state==next)return;
        D3D12_RESOURCE_BARRIER b{};
        b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition={resource.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,state,next};
        cmd->ResourceBarrier(1,&b);
        state=next;
    }
    sl::Resource describe() const {
        return {sl::ResourceType::eTex2d,resource.Get(),uint32_t(state)};
    }
};
struct SharedFrame {
    ComPtr<ID3D12Resource> exchange;
    vk::UniqueDeviceMemory memory;
    vk::UniqueBuffer buffer;
    std::array<D3D12_PLACED_SUBRESOURCE_FOOTPRINT,PlaneCount> offsets{};
    std::array<Texture,PlaneCount> planes;
    Texture scaled,hudless,alpha;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    Post params{};
    bool interpolate{};
    FsrInput motion{};
    UINT64 done{};
};
struct Timeline {
    ComPtr<ID3D12Fence> fence;
    vk::UniqueSemaphore semaphore;
    void init(Context& ctx,ID3D12Device* dev){
        hr(dev->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&fence)),"Shared fence");
        SharedHandle handle(dev,fence.Get());
        vk::SemaphoreTypeCreateInfo type(vk::SemaphoreType::eTimeline,0);
        vk::SemaphoreCreateInfo create{};
        create.pNext=&type;
        semaphore=ctx.device->createSemaphoreUnique(create);
        const auto import=reinterpret_cast<PFN_vkImportSemaphoreWin32HandleKHR>(
            ctx.device->getProcAddr("vkImportSemaphoreWin32HandleKHR"));
        if(!import)throw std::runtime_error("D3D12 fence sharing unavailable");
        VkImportSemaphoreWin32HandleInfoKHR info{};
        info.sType=VK_STRUCTURE_TYPE_IMPORT_SEMAPHORE_WIN32_HANDLE_INFO_KHR;
        info.semaphore=*semaphore;
        info.handleType=VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_D3D12_FENCE_BIT;
        info.handle=handle.value;
        check(import(*ctx.device,&info),"Import D3D12 fence");
    }
};
DXGI_FORMAT planeFormat(Plane p,vk::Format depth){
    switch(p){
    case Color:return DXGI_FORMAT_R16G16B16A16_FLOAT;
    case Depth:return depth==vk::Format::eD32Sfloat?DXGI_FORMAT_R32_FLOAT:DXGI_FORMAT_R16_UNORM;
    case Velocity:return DXGI_FORMAT_R16G16_FLOAT;
    case UI:return UiFormat==HdrFormat?DXGI_FORMAT_R16G16B16A16_FLOAT:DXGI_FORMAT_R8G8B8A8_UNORM;
    default:throw std::logic_error("Unknown shared surface");
    }
}
void texture(ID3D12Device* device,Texture& t,vk::Extent2D size,DXGI_FORMAT format,D3D12_RESOURCE_FLAGS flags){
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type=D3D12_HEAP_TYPE_DEFAULT;heap.CreationNodeMask=heap.VisibleNodeMask=1;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width=size.width;desc.Height=size.height;
    desc.DepthOrArraySize=desc.MipLevels=1;
    desc.Format=format;desc.SampleDesc.Count=1;desc.Flags=flags;
    hr(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,common,nullptr,
        IID_PPV_ARGS(&t.resource)),"Create frame texture");
}
void sharedBuffer(Context& ctx,ID3D12Device* device,SharedFrame& frame,UINT64 bytes){
    const auto type=vk::ExternalMemoryHandleTypeFlagBits::eD3D12Resource;
    vk::ExternalMemoryBufferCreateInfo ext(type);
    vk::BufferCreateInfo info({},bytes,vk::BufferUsageFlagBits::eTransferDst);
    info.pNext=&ext;
    frame.buffer=ctx.device->createBufferUnique(info);
    const auto req=ctx.device->getBufferMemoryRequirements(*frame.buffer);
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type=D3D12_HEAP_TYPE_DEFAULT;heap.CreationNodeMask=heap.VisibleNodeMask=1;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width=std::max<uint64_t>(req.size,bytes);
    desc.Height=desc.SampleDesc.Count=1;desc.MipLevels=desc.DepthOrArraySize=1;
    desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    hr(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_SHARED,&desc,common,nullptr,
        IID_PPV_ARGS(&frame.exchange)),"Create GPU transfer buffer");
    SharedHandle handle(device,frame.exchange.Get());
    auto query=reinterpret_cast<PFN_vkGetMemoryWin32HandlePropertiesKHR>(
        ctx.device->getProcAddr("vkGetMemoryWin32HandlePropertiesKHR"));
    if(!query)throw std::runtime_error("Shared D3D12 memory is unavailable");
    VkMemoryWin32HandlePropertiesKHR props{};
    props.sType=VK_STRUCTURE_TYPE_MEMORY_WIN32_HANDLE_PROPERTIES_KHR;
    check(query(*ctx.device,VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D12_RESOURCE_BIT,handle.value,&props),"Query shared heap");
    const auto mem=ctx.gpu.getMemoryProperties();
    uint32_t index=0;
    for(;index<mem.memoryTypeCount;++index){
        if((props.memoryTypeBits&req.memoryTypeBits&(1u<<index)) &&
            (mem.memoryTypes[index].propertyFlags&vk::MemoryPropertyFlagBits::eDeviceLocal))break;
    }
    if(index>=mem.memoryTypeCount)throw std::runtime_error("No compatible shared VRAM heap");
    VkImportMemoryWin32HandleInfoKHR import{};
    import.sType=VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR;
    import.handleType=VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D12_RESOURCE_BIT;
    import.handle=handle.value;
    vk::MemoryDedicatedAllocateInfo dedicated({},*frame.buffer);
    dedicated.pNext=&import;
    vk::MemoryAllocateInfo allocation(device->GetResourceAllocationInfo(0,1,&desc).SizeInBytes,index);
    allocation.pNext=&dedicated;
    frame.memory=ctx.device->allocateMemoryUnique(allocation);
    ctx.device->bindBufferMemory(*frame.buffer,*frame.memory,0);
}
} // namespace

struct DxPresenter::Data {
    Context& ctx;
    GenerationApi api;
    using Before=HRESULT (*)(IDXGISwapChain*,UINT,UINT,bool&);
    using After=HRESULT (*)(UINT);
    Before before{};
    After after{};
    HWND hwnd{};
    std::filesystem::path shaders;
    std::filesystem::path amdPath;
    std::unique_ptr<FidelityFX> fsr;
    bool amdScale{},amdFG{};
    ComPtr<IDXGIFactory4> factory;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12Device> streamDevice;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12CommandQueue> nativeQueue,streamQueue;
    ComPtr<ID3D12RootSignature> signature;
    ComPtr<ID3D12PipelineState> pipeline;
    Timeline ready,finished;
    UINT64 serial{};
    ComPtr<IDXGISwapChain4> swap;
    ComPtr<ID3D12Resource> capture;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT readLayout{};
    std::array<ComPtr<ID3D12Resource>,buffers> back;
    ComPtr<ID3D12DescriptorHeap> rtvs,srvs;
    std::array<SharedFrame,FramesInFlight> frames;
    vk::Extent2D size{},render{};
    DXGI_FORMAT format=DXGI_FORMAT_UNKNOWN;
    bool tearing{},hdr{},generating{};
    float peak{};
    UINT activeSlot{};
    UINT64 issued{};
    Data(Context& c,GenerationApi a,const std::filesystem::path& path):ctx(c),api(a),shaders(path),
        amdPath(std::filesystem::absolute(path).parent_path()/"FidelityFX"){}
    D3D12_CPU_DESCRIPTOR_HANDLE rtv(UINT index)const{
        auto h=rtvs->GetCPUDescriptorHandleForHeapStart();
        h.ptr+=SIZE_T(index)*device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        return h;
    }
    void wait(UINT64 value){
        if(!value)return;
        auto done=finished.fence->GetCompletedValue();
        if(done==UINT64_MAX)hr(device->GetDeviceRemovedReason(),"Frame generation device lost");
        if(done>=value)return;
        auto event=CreateEventW(nullptr,FALSE,FALSE,nullptr);
        if(!event)throw std::runtime_error("Cannot create frame completion event");
        const auto registered=finished.fence->SetEventOnCompletion(value,event);
        const auto result=SUCCEEDED(registered)?WaitForSingleObject(event,12000):WAIT_FAILED;
        CloseHandle(event);
        if(result!=WAIT_OBJECT_0)throw std::runtime_error("Timed out waiting for DXGI presentation");
    }
    void createPipeline(const std::filesystem::path& path);
    void createFrames();
    void encode(SharedFrame&,UINT,sl::FrameToken*,sl::ViewportHandle&,bool);
};

DxPresenter::DxPresenter(Context& ctx,Window& window,GenerationApi api,const std::filesystem::path& path)
    :d(std::make_unique<Data>(ctx,api,path)){
    auto& x=*d;
    x.hwnd=static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(window.handle()),SDL_PROP_WINDOW_WIN32_HWND_POINTER,nullptr));
    if(!x.hwnd)throw std::runtime_error("Missing Windows presentation handle");
    auto props=ctx.gpu.getProperties2<vk::PhysicalDeviceProperties2,vk::PhysicalDeviceIDProperties>();
    auto& id=props.get<vk::PhysicalDeviceIDProperties>();
    LUID luid{};
    static_assert(sizeof(luid)==VK_LUID_SIZE);
    std::memcpy(&luid,id.deviceLUID.data(),sizeof(luid));
    hr(CreateDXGIFactory2(0,IID_PPV_ARGS(&x.factory)),"DXGI factory");
    ComPtr<IDXGIAdapter1> adapter;
    hr(x.factory->EnumAdapterByLuid(luid,IID_PPV_ARGS(&adapter)),"Match Vulkan adapter");
    ComPtr<IDXGIFactory5> cap;
    BOOL tearing=FALSE;
    if(SUCCEEDED(x.factory.As(&cap)))cap->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING,&tearing,sizeof(tearing));
    x.tearing=tearing==TRUE;
    hr(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_12_0,IID_PPV_ARGS(&x.device)),"D3D12 device");
    if(api.setDevice){
        sdk(api.setDevice(x.device.Get()),"slSetD3DDevice");
        sdk(api.upgrade(reinterpret_cast<void**>(x.factory.GetAddressOf())),"Upgrade DXGI factory");
        // AMD must receive native ID3D12Device and command lists. Only the
        // NVIDIA queue creation needs to travel through the Streamline proxy.
        x.streamDevice=x.device;
        sdk(api.upgrade(reinterpret_cast<void**>(x.streamDevice.GetAddressOf())),"Upgrade D3D12 device");
    }
    D3D12_COMMAND_QUEUE_DESC q{};
    q.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
    hr(x.device->CreateCommandQueue(&q,IID_PPV_ARGS(&x.nativeQueue)),"Native presentation queue");
    if(x.streamDevice)hr(x.streamDevice->CreateCommandQueue(&q,IID_PPV_ARGS(&x.streamQueue)),"Streamline presentation queue");
    x.ready.init(ctx,x.device.Get());
    x.finished.init(ctx,x.device.Get());
    ctx.log.info("Same-adapter Vulkan to D3D12 shared GPU buffer, bidirectional timeline synchronization");
}
DxPresenter::~DxPresenter()=default;


void DxPresenter::Data::createPipeline(const std::filesystem::path& path){
    if(!signature){
        D3D12_DESCRIPTOR_RANGE textures{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,3,0,0,0};
        D3D12_ROOT_PARAMETER params[2]{};
        params[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[0].Constants={0,0,32};
        params[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        params[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[1].DescriptorTable={1,&textures};
        params[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_STATIC_SAMPLER_DESC samplers[3]{};
        for(UINT i=0;i<3;++i){
            auto& s=samplers[i];
            s.Filter=i==0?D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT:D3D12_FILTER_MIN_MAG_MIP_POINT;
            s.AddressU=s.AddressV=s.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            s.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;
            s.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;s.ShaderRegister=i;
            s.MaxAnisotropy=1;
        }
        D3D12_ROOT_SIGNATURE_DESC layout{2,params,3,samplers,D3D12_ROOT_SIGNATURE_FLAG_NONE};
        ComPtr<ID3DBlob> blob;
        hr(D3D12SerializeRootSignature(&layout,D3D_ROOT_SIGNATURE_VERSION_1,&blob,nullptr),"Post layout");
        hr(device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&signature)),"Post signature");
    }
    const auto vert=loadDxil(path/"Present.vertex.dxil");
    const auto frag=loadDxil(path/"Present.fragment.dxil");
    D3D12_GRAPHICS_PIPELINE_STATE_DESC p{};
    p.pRootSignature=signature.Get();p.VS={vert.data(),vert.size()};p.PS={frag.data(),frag.size()};
    p.SampleDesc.Count=1;p.SampleMask=UINT_MAX;
    p.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    p.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
    p.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
    p.RasterizerState.DepthClipEnable=TRUE;
    p.NumRenderTargets=3;
    p.RTVFormats[0]=p.RTVFormats[1]=format;
    p.RTVFormats[2]=amdFG?DXGI_FORMAT_R16G16B16A16_FLOAT:DXGI_FORMAT_R8_UNORM;
    auto& blend=p.BlendState.RenderTarget[0];
    blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE;
    blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO;
    blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;
    blend.LogicOp=D3D12_LOGIC_OP_NOOP;
    blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
    ComPtr<ID3D12PipelineState> next;
    hr(device->CreateGraphicsPipelineState(&p,IID_PPV_ARGS(&next)),"DXIL presentation pipeline");
    pipeline=std::move(next);
    shaders=path;
}

void DxPresenter::Data::createFrames(){
    const D3D12_DESCRIPTOR_HEAP_DESC rt{D3D12_DESCRIPTOR_HEAP_TYPE_RTV,buffers+2*FramesInFlight,D3D12_DESCRIPTOR_HEAP_FLAG_NONE,0};
    const D3D12_DESCRIPTOR_HEAP_DESC srv{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,3*FramesInFlight,D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,0};
    hr(device->CreateDescriptorHeap(&rt,IID_PPV_ARGS(&rtvs)),"Render target descriptors");
    hr(device->CreateDescriptorHeap(&srv,IID_PPV_ARGS(&srvs)),"Post texture descriptors");
    for(UINT i=0;i<buffers;++i){
        hr(swap->GetBuffer(i,IID_PPV_ARGS(&back[i])),"DXGI back buffer");
        device->CreateRenderTargetView(back[i].Get(),nullptr,rtv(i));
    }
    for(UINT slot=0;slot<FramesInFlight;++slot){
        auto& f=frames[slot];
        hr(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&f.allocator)),"DX allocator");
        hr(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,f.allocator.Get(),nullptr,IID_PPV_ARGS(&f.list)),"DX list");
        hr(f.list->Close(),"Initialize DX list");
        UINT64 bytes=0;
        for(UINT i=0;i<PlaneCount;++i){
            auto& tex=f.planes[i];
            texture(device.Get(),tex,i==UI?size:render,planeFormat(Plane(i),ctx.depthFormat),D3D12_RESOURCE_FLAG_NONE);
            auto desc=tex.resource->GetDesc();
            device->GetCopyableFootprints(&desc,0,1,bytes,&f.offsets[i],nullptr,nullptr,nullptr);
            const auto& fp=f.offsets[i];
            bytes=(fp.Offset+UINT64(fp.Footprint.RowPitch)*fp.Footprint.Height+511)&~UINT64(511);
        }
        sharedBuffer(ctx,device.Get(),f,bytes);
        if(ctx.presentation.active())texture(device.Get(),f.scaled,size,DXGI_FORMAT_R16G16B16A16_FLOAT,D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
        texture(device.Get(),f.hudless,size,format,D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
        texture(device.Get(),f.alpha,size,amdFG?DXGI_FORMAT_R16G16B16A16_FLOAT:DXGI_FORMAT_R8_UNORM,D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
        device->CreateRenderTargetView(f.hudless.resource.Get(),nullptr,rtv(buffers+2*slot));
        device->CreateRenderTargetView(f.alpha.resource.Get(),nullptr,rtv(buffers+2*slot+1));
        const auto stride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        auto handle=srvs->GetCPUDescriptorHandleForHeapStart();
        handle.ptr+=SIZE_T(3*slot)*stride;
        for(auto source:{f.scaled.resource?f.scaled.resource.Get():f.planes[Color].resource.Get(),
                         f.planes[UI].resource.Get(),f.planes[Depth].resource.Get()}){
            device->CreateShaderResourceView(source,nullptr,handle);handle.ptr+=stride;
        }
    }
}

void DxPresenter::create(vk::Extent2D output,vk::Extent2D render,DisplayOutput encoding,sl::DLSSGOptions& opts,
                         bool amdScale,bool amdFG){
    auto& x=*d;
    x.size=output;x.render=render;
    x.generating=opts.mode==sl::DLSSGMode::eOn;
    x.amdScale=amdScale;x.amdFG=amdFG;
    x.queue=amdFG || !x.streamQueue ? x.nativeQueue : x.streamQueue;
    x.hdr=encoding==DisplayOutput::HDR10;
    x.format=x.hdr?DXGI_FORMAT_R10G10B10A2_UNORM:DXGI_FORMAT_R8G8B8A8_UNORM;
    x.createPipeline(x.shaders);
    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width=output.width;desc.Height=output.height;desc.Format=x.format;
    desc.BufferCount=buffers;desc.SampleDesc.Count=1;desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;desc.Scaling=DXGI_SCALING_STRETCH;
    desc.AlphaMode=DXGI_ALPHA_MODE_IGNORE;
    desc.Flags=x.tearing?DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING:0;
    if(amdScale||amdFG){
        x.fsr=std::make_unique<FidelityFX>(x.amdPath);
        x.fsr->create(x.device.Get(),output.width,output.height,render.width,render.height,x.format,x.hdr,amdScale,amdFG,x.ctx.reverseDepth);
    }
    if(amdFG){
        // Give FSR its own native DXGI factory. Never stack two interpolation proxies.
        ComPtr<IDXGIFactory4> native;
        hr(CreateDXGIFactory2(0,IID_PPV_ARGS(&native)),"FSR DXGI factory");
        x.fsr->swapchain(x.hwnd,native.Get(),x.queue.Get(),desc,x.swap.GetAddressOf());
        // A second swapchain proxy would hold references to FSR's proxy.
        // Notify the common plugin only, once per real frame (SL 2.14.16).
        if(x.api.feature){
            void* before{};void* after{};
            sdk(x.api.feature(sl::kFeatureCommon,"slHookPresent",before),"Find common present");
            sdk(x.api.feature(sl::kFeatureCommon,"slHookAfterPresent",after),"Find common after-present");
            x.before=reinterpret_cast<Data::Before>(before);
            x.after=reinterpret_cast<Data::After>(after);
        }
    }else{
        ComPtr<IDXGISwapChain1> chain;
        hr(x.factory->CreateSwapChainForHwnd(x.queue.Get(),x.hwnd,&desc,nullptr,nullptr,&chain),"DXGI swapchain");
        hr(chain.As(&x.swap),"DXGI 1.5 swapchain");
    }
    x.factory->MakeWindowAssociation(x.hwnd,DXGI_MWA_NO_ALT_ENTER);
    const auto space=x.hdr?DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020:DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
    UINT support{};
    hr(x.swap->CheckColorSpaceSupport(space,&support),"Check display transfer");
    if(!(support&DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT))throw std::runtime_error("Display color space unsupported by DXGI");
    hr(x.swap->SetColorSpace1(space),"DXGI display transfer");
    x.createFrames();
    opts.numBackBuffers=buffers;
    opts.colorWidth=output.width;opts.colorHeight=output.height;
    opts.mvecDepthWidth=render.width;opts.mvecDepthHeight=render.height;
    opts.colorBufferFormat=opts.hudLessBufferFormat=x.format;
    opts.depthBufferFormat=planeFormat(Depth,x.ctx.depthFormat);
    opts.mvecBufferFormat=planeFormat(Velocity,x.ctx.depthFormat);
    opts.uiBufferFormat=DXGI_FORMAT_R8_UNORM;
    x.ctx.log.info("DXGI presentation | {} | {} | {} backbuffers",x.hdr?"10-bit HDR10 PQ":"8-bit SDR",
                   amdFG?"FSR post-interpolation HUD":"UI alpha R8",buffers);
}

void DxPresenter::transfer(vk::CommandBuffer cmd,uint32_t slot,const FrameResources& resources,bool interpolate,bool resume){
    auto& x=*d;
    auto& f=x.frames.at(slot);
    const auto& view=resources.view;
    const auto& temporal=resources.temporal;
    f.motion={temporal.jitterPixels,glm::inverse(view.cameraView),
              temporal.reset?16.67f:std::clamp((view.seconds-temporal.previousSeconds)*1000.f,1.f,100.f),
              view.nearPlane,view.farPlane,view.fov,temporal.reset||resume};
    f.interpolate=interpolate;
    f.params={temporal.clipToPrevious,{float(x.render.width),float(x.render.height),temporal.jitterPixels.x,temporal.jitterPixels.y},
              {float(x.size.width),float(x.size.height),view.exposureEV,float(!view.overlay.empty())},
              {x.hdr?2.f:1.f,x.hdr?view.hdrPeakNits:float(temporal.reset),float(view.showMotion),
               x.hdr?view.uiWhiteNits:daylight(view.solarHour).day},view.postParams};
    f.params.clip=displayFrame(view,temporal.jitterPixels,daylight(view.solarHour).day);
    // The motion pass has already consumed the jitter values.
    f.params.render.z=x.amdFG&&interpolate?1.f:0.f;
    if(x.hdr)f.params.render.w=std::clamp(view.hdrPaperWhite,100.f,400.f);
    using Stage=vk::PipelineStageFlagBits2;
    using Access=vk::AccessFlagBits2;
    const auto imageLayout=vk::ImageLayout::eTransferSrcOptimal;
    const auto family=x.ctx.graphicsFamily;
    const auto buf=*f.buffer;
    // Explicit external queue-family ownership in both directions. A frame
    // slot cannot be reused before DX has consumed its bytes and signaled.
    const vk::BufferMemoryBarrier2 acquire(Stage::eNone,{},Stage::eCopy,Access::eTransferWrite,
        VK_QUEUE_FAMILY_EXTERNAL,family,buf,0,VK_WHOLE_SIZE);
    cmd.pipelineBarrier2(vk::DependencyInfo{}.setBufferMemoryBarriers(acquire));
    const std::array input{resources.hdr,resources.depth,resources.motion,resources.ui};
    for(UINT i=0;i<PlaneCount;++i){
        const auto& src=input[i];
        const auto aspect=i==Depth?vk::ImageAspectFlagBits::eDepth:vk::ImageAspectFlagBits::eColor;
        const vk::ImageMemoryBarrier2 barrier(Stage::eAllGraphics,Access::eMemoryWrite|Access::eMemoryRead,Stage::eCopy,
            Access::eTransferRead,src.layout,imageLayout,VK_QUEUE_FAMILY_IGNORED,VK_QUEUE_FAMILY_IGNORED,
            src.image->image(),{aspect,0,1,0,1});
        cmd.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(barrier));
        const auto& fp=f.offsets[i];
        const UINT pixel=src.format==HdrFormat?8:src.format==vk::Format::eD16Unorm?2:4;
        vk::BufferImageCopy copy(fp.Offset,fp.Footprint.RowPitch/pixel,0,{aspect,0,0,1},{},{src.size.width,src.size.height,1});
        cmd.copyImageToBuffer(src.image->image(),imageLayout,buf,copy);
    }
    const vk::BufferMemoryBarrier2 release(Stage::eCopy,Access::eTransferWrite,Stage::eNone,{},
        family,VK_QUEUE_FAMILY_EXTERNAL,buf,0,VK_WHOLE_SIZE);
    cmd.pipelineBarrier2(vk::DependencyInfo{}.setBufferMemoryBarriers(release));
}


void DxPresenter::Data::encode(SharedFrame& f,UINT index,sl::FrameToken* token,sl::ViewportHandle& viewport,bool sr){
    auto cmd=f.list.Get();
    hr(f.allocator->Reset(),"Reset frame allocator");
    hr(cmd->Reset(f.allocator.Get(),nullptr),"Open frame list");
    for(UINT i=0;i<PlaneCount;++i){
        f.planes[i].move(cmd,D3D12_RESOURCE_STATE_COPY_DEST);
        D3D12_TEXTURE_COPY_LOCATION src{},dst{};
        src.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        src.pResource=f.exchange.Get();src.PlacedFootprint=f.offsets[i];
        dst.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        dst.pResource=f.planes[i].resource.Get();
        cmd->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
        f.planes[i].move(cmd,readable);
    }
    constexpr auto life=sl::ResourceLifecycle::eValidUntilPresent;
    const sl::Extent renderArea{0,0,render.width,render.height},full{0,0,size.width,size.height};
    auto depth=f.planes[Depth].describe(),velocity=f.planes[Velocity].describe();
    auto* list=reinterpret_cast<sl::CommandBuffer*>(cmd);
    if(amdScale){
        f.scaled.move(cmd,uav);
        fsr->upscale(cmd,f.motion,f.planes[Color].resource.Get(),f.planes[Depth].resource.Get(),
                     f.planes[Velocity].resource.Get(),f.scaled.resource.Get());
        f.scaled.move(cmd,readable);
    }else if(sr){
        f.scaled.move(cmd,uav);
        auto color=f.planes[Color].describe(),scaled=f.scaled.describe();
        const sl::ResourceTag tags[]{
            {&color,sl::kBufferTypeScalingInputColor,life,&renderArea},
            {&depth,sl::kBufferTypeDepth,life,&renderArea},
            {&velocity,sl::kBufferTypeMotionVectors,life,&renderArea},
            {&scaled,sl::kBufferTypeScalingOutputColor,life,&full}};
        sdk(api.tag(*token,viewport,tags,4,list),"Tag DLSS inputs");
        const sl::BaseStructure* input[]{&viewport};
        sdk(api.evaluate(sl::kFeatureDLSS,*token,input,1,list),"Evaluate DLSS");
        f.scaled.move(cmd,readable);
    }
    Texture screen{back[index]};
    screen.move(cmd,target);
    f.hudless.move(cmd,target);f.alpha.move(cmd,target);
    const D3D12_CPU_DESCRIPTOR_HANDLE outputs[]{rtv(index),rtv(buffers+2*activeSlot),rtv(buffers+2*activeSlot+1)};
    const D3D12_VIEWPORT area{0,0,float(size.width),float(size.height),0,1};
    const D3D12_RECT rect{0,0,LONG(size.width),LONG(size.height)};
    cmd->OMSetRenderTargets(3,outputs,FALSE,nullptr);
    cmd->RSSetViewports(1,&area);cmd->RSSetScissorRects(1,&rect);
    cmd->SetPipelineState(pipeline.Get());
    cmd->SetGraphicsRootSignature(signature.Get());
    ID3D12DescriptorHeap* heaps[]{srvs.Get()};
    cmd->SetDescriptorHeaps(1,heaps);
    auto handle=srvs->GetGPUDescriptorHandleForHeapStart();
    handle.ptr+=UINT64(activeSlot*3)*device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    cmd->SetGraphicsRoot32BitConstants(0,32,&f.params,0);
    cmd->SetGraphicsRootDescriptorTable(1,handle);
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd->DrawInstanced(3,1,0,0);
    if(capture){
        auto& finalColor=amdFG&&f.interpolate?f.hudless:screen;
        finalColor.move(cmd,D3D12_RESOURCE_STATE_COPY_SOURCE);
        D3D12_TEXTURE_COPY_LOCATION dst{},src{};
        dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        dst.PlacedFootprint=readLayout;dst.pResource=capture.Get();
        src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;src.pResource=finalColor.resource.Get();
        cmd->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
    }
    screen.move(cmd,common);
    f.hudless.move(cmd,readable);f.alpha.move(cmd,readable);
    auto hud=f.hudless.describe(),alpha=f.alpha.describe();
    const sl::ResourceTag tags[]{
        {&depth,sl::kBufferTypeDepth,life,&renderArea},
        {&velocity,sl::kBufferTypeMotionVectors,life,&renderArea},
        {&hud,sl::kBufferTypeHUDLessColor,life,&full},
        {&alpha,sl::kBufferTypeUIAlpha,life,&full},
        {nullptr,sl::kBufferTypeBackbuffer,life,&full}};
    if(amdFG){
        if(f.interpolate)fsr->prepare(cmd,f.motion,f.planes[Depth].resource.Get(),f.planes[Velocity].resource.Get(),f.alpha.resource.Get());
        else fsr->pause();
    }
    else if(generating&&f.interpolate)sdk(api.tag(*token,viewport,tags,5,list),"Tag DLSS-G inputs");
    else if(generating&&token){
        const sl::ResourceTag clear[]{
            {nullptr,sl::kBufferTypeHUDLessColor,life,nullptr},
            {nullptr,sl::kBufferTypeUIAlpha,life,nullptr},
            {nullptr,sl::kBufferTypeBackbuffer,life,&full}};
        sdk(api.tag(*token,viewport,clear,3,list),"Clear interpolation-only UI tags");
    }
    else if(token)sdk(api.tag(*token,viewport,&tags[4],1,list),"Tag full backbuffer extent");
    hr(cmd->Close(),"Close frame list");
}

void DxPresenter::submit(uint32_t slot,vk::CommandBuffer cmd,vk::Fence complete,sl::FrameToken* token,
                         sl::ViewportHandle& viewport,bool sr,bool capture){
    auto& x=*d;
    auto& f=x.frames.at(slot);
    x.activeSlot=slot;
    x.wait(f.done);
    if(x.hdr&&x.peak!=f.params.flags.y){
        DXGI_HDR_METADATA_HDR10 meta{{35400,14600},{8500,39850},{6550,2300},{15635,16450},
            UINT(f.params.flags.y*10000),10,UINT16(f.params.flags.y),0};
        hr(x.swap->SetHDRMetaData(DXGI_HDR_METADATA_TYPE_HDR10,sizeof(meta),&meta),"Set HDR10 metadata");
        x.peak=f.params.flags.y;
        x.ctx.log.info("DXGI HDR10 mastering peak {} nits",x.peak);
    }
    const auto index=x.swap->GetCurrentBackBufferIndex();
    if(index>=buffers)throw std::runtime_error("Invalid DXGI buffer index");
    if(capture){
        auto desc=x.back[index]->GetDesc();
        UINT64 bytes{};
        x.device->GetCopyableFootprints(&desc,0,1,0,&x.readLayout,nullptr,nullptr,&bytes);
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type=D3D12_HEAP_TYPE_READBACK;heap.CreationNodeMask=heap.VisibleNodeMask=1;
        D3D12_RESOURCE_DESC buffer{};
        buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=bytes;
        buffer.Height=buffer.SampleDesc.Count=1;buffer.DepthOrArraySize=buffer.MipLevels=1;
        buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        hr(x.device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,
            D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&x.capture)),"Frame readback");
    }
    x.encode(f,index,token,viewport,sr);
    const auto signal=++x.serial;
    const vk::SemaphoreSubmitInfo wait(*x.finished.semaphore,f.done,vk::PipelineStageFlagBits2::eAllCommands);
    const vk::SemaphoreSubmitInfo ready(*x.ready.semaphore,signal,vk::PipelineStageFlagBits2::eAllCommands);
    const vk::CommandBufferSubmitInfo command(cmd);
    vk::SubmitInfo2 submit;
    if(f.done)submit.setWaitSemaphoreInfos(wait);
    submit.setSignalSemaphoreInfos(ready).setCommandBufferInfos(command);
    x.ctx.device->resetFences(complete);
    x.ctx.graphics.submit2(submit,complete);
    hr(x.queue->Wait(x.ready.fence.Get(),signal),"Wait for Vulkan inputs");
    ID3D12CommandList* lists[]{f.list.Get()};
    x.queue->ExecuteCommandLists(1,lists);
    x.issued=signal;
}
void DxPresenter::present(){
    auto& x=*d;
    const bool sync=!x.generating&&!x.amdFG&&x.ctx.vsync;
    const UINT flags=!sync&&x.tearing?DXGI_PRESENT_ALLOW_TEARING:0;
    bool skip=false;
    if(x.amdFG&&x.before)hr(x.before(x.swap.Get(),0,flags,skip),"Notify common present");
    const auto result=x.swap->Present(sync?1:0,flags);
    if(x.amdFG&&x.after)hr(x.after(flags),"Notify common after-present");
    hr(x.queue->Signal(x.finished.fence.Get(),x.issued),"Signal DXGI consumption");
    x.frames[x.activeSlot].done=x.issued;
    hr(result,"Present generated frames");
}
void DxPresenter::idle(){
    if(!d->queue || !d->finished.fence)return;
    if(d->fsr)d->fsr->drain();
    const auto value=++d->serial;
    hr(d->queue->Signal(d->finished.fence.Get(),value),"Drain presentation queue");
    d->wait(value);
}
void DxPresenter::save(const char* path){
    auto& x=*d;
    x.wait(x.issued);
    const size_t row=size_t(x.size.width)*4;
    std::vector<uint8_t> pixels(row*x.size.height);
    void* source{};
    hr(x.capture->Map(0,nullptr,&source),"Map captured frame");
    for(UINT i=0;i<x.size.height;++i)
        std::memcpy(pixels.data()+i*row,static_cast<uint8_t*>(source)+i*size_t(x.readLayout.Footprint.RowPitch),row);
    const D3D12_RANGE none{};
    x.capture->Unmap(0,&none);
    x.capture.Reset();
    const auto peak=saveFramePng(pixels.data(),x.size,x.hdr?vk::Format::eA2B10G10R10UnormPack32:vk::Format::eR8G8B8A8Unorm,path);
    if(x.hdr)x.ctx.log.info("DXGI HDR10 readback: peak {:.1f} nits",peak);
}
void DxPresenter::reset(){
    for(auto& f:d->frames){
        f.buffer.reset();
        f.memory.reset();
        f=SharedFrame{};
    }
    d->srvs.Reset();d->rtvs.Reset();
    d->back={};d->fsr.reset();d->swap.Reset();d->peak=0;
}
uint64_t DxPresenter::generated() const {return d->fsr?d->fsr->generated():0;}
void DxPresenter::reload(const std::filesystem::path& dir){
    idle();
    d->createPipeline(dir);
}
} // namespace be::vulkan
