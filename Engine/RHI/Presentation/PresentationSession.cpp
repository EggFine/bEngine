#if defined(BE_STREAMLINE)
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <psapi.h>
#endif
#include "RHI/Presentation/PresentationSession.hpp"
#include "RHI/Vulkan/Memory.hpp"
#include <algorithm>
#include <stdexcept>
#include <vector>

#if defined(BE_STREAMLINE)
#include <vulkan/vulkan_win32.h>
#include <SDL3/SDL.h>
#include <sl.h>
#include <sl_dlss.h>
#include <sl_dlss_g.h>
#include <sl_reflex.h>
#include <sl_pcl.h>
#include <sl_helpers_vk.h>
#include <sl_security.h>
#include "RHI/Presentation/Windows/DxPresenter.hpp"
#endif

namespace be::vulkan {

#if defined(BE_STREAMLINE)
namespace {
void checked(sl::Result status, const char* function) {
    if (status != sl::Result::eOk) {
        throw std::runtime_error(std::string(function) + " returned Streamline status " + std::to_string(int(status)));
    }
}

sl::float4x4 rows(const glm::mat4& m) {
    // GLM column vectors become SL row vectors by transposing the transform.
    sl::float4x4 result;
    for (uint32_t i=0;i<4;++i) result[i] = {m[i].x,m[i].y,m[i].z,m[i].w};
    return result;
}

sl::Resource describe(const SdkImage& image) {
    sl::Resource r(sl::ResourceType::eTex2d,static_cast<VkImage>(image.image->image()),
                   image.image->memory(),static_cast<VkImageView>(image.image->view()),uint32_t(image.layout));
    r.width = image.size.width;
    r.height = image.size.height;
    r.nativeFormat = uint32_t(image.format);
    r.mipLevels = r.arrayLayers = 1;
    r.flags = 0;
    r.usage = VkImageUsageFlags(image.usage);
    return r;
}

void addExtensions(std::vector<const char*>& dest, uint32_t count, const char** values) {
    for (uint32_t i=0;i<count;++i) {
        const auto name = std::string_view(values[i]);
        // KHR and EXT buffer device address are mutually exclusive.
        if (name == "VK_EXT_buffer_device_address") continue;
        if (std::ranges::none_of(dest,[&](const char* item){return item==name;})) dest.push_back(values[i]);
    }
}
} // namespace

struct PresentationSession::Impl {
    HMODULE module{};
    spdlog::logger* log{};
    bool initialized{}, enabled{}, allocated{};
    sl::ViewportHandle viewport{0u};
    sl::DLSSOptions settings{};
    sl::FeatureRequirements requirements{};
    PFun_slShutdown* shutdown{};
    PFun_slFreeResources* freeResources{};
    PFun_slGetNewFrameToken* getToken{};
    PFun_slSetConstants* setConstants{};
    PFun_slSetTagForFrame* tag{};
    PFun_slEvaluateFeature* evaluate{};
    PFun_slDLSSGetOptimalSettings* optimal{};
    PFun_slDLSSSetOptions* setOptions{};
    std::wstring pluginPath;
    const wchar_t* root{};
    sl::Feature features[5]{sl::kFeatureDLSS,sl::kFeatureDLSS_G,sl::kFeatureDLSS_RR,sl::kFeatureReflex,sl::kFeaturePCL};
    bool probe{};
    bool requestSR{};
    uint32_t multiplier = 1;
    bool external{}, fsrGeneration{}, supportsGeneration{};
    FsrMode fsr=FsrMode::Off;
    LatencyMode reflex=LatencyMode::Off;
    std::filesystem::path shaderPath;
    std::unique_ptr<DxPresenter> dx;
    uint32_t minSize{};
    PFun_slDLSSGGetState* getState{};
    PFun_slDLSSGSetOptions* setGeneration{};
    PFun_slReflexSleep* sleep{};
    PFun_slPCLSetMarker* marker{};
    sl::FrameToken* token{};
    uint32_t seq{};
    uint32_t maxGenerated{};
    uint64_t rendered{}, presented{};
    bool fgConfigured{};
    bool waitForPresent{},resuming{},interpolating{};
    sl::DLSSGOptions pending{};


    template<class Fn> Fn* feature(sl::Feature id, const char* name) const {
        void* fn{};
        checked(symbol<PFun_slGetFeatureFunction>("slGetFeatureFunction")(id,name,fn),name);
        return reinterpret_cast<Fn*>(fn);
    }

    template<class Fn> Fn* symbol(const char* name) const {
        auto fn = reinterpret_cast<Fn*>(GetProcAddress(module,name));
        if (!fn) throw std::runtime_error(std::string("Missing Streamline export ") + name);
        return fn;
    }

    ~Impl() {
        if (initialized) {
            if (allocated) freeResources(sl::kFeatureDLSS,viewport);
            shutdown();
        }
        dx.reset();
        if (module) FreeLibrary(module);
    }
};

PresentationSession::PresentationSession() = default;
PresentationSession::~PresentationSession() = default;

void PresentationSession::initialize(const RendererOptions& opt, spdlog::logger& log) {
    if (opt.upscaling==DlssMode::Native && !opt.probe && !opt.externalPresentation()) return;
    // The driver's NGX updater can outlive this process. Don't hand it CTest's
    // output pipes: a lingering writer prevents CTest from observing EOF.
    for (DWORD which : {STD_OUTPUT_HANDLE,STD_ERROR_HANDLE}) {
        const HANDLE stream = GetStdHandle(which);
        if (stream && stream!=INVALID_HANDLE_VALUE && GetFileType(stream)==FILE_TYPE_PIPE)
            SetHandleInformation(stream,HANDLE_FLAG_INHERIT,0);
    }
    impl_ = std::make_unique<Impl>();
    auto& s = *impl_;
    s.log = &log;
    s.shaderPath=opt.shaderDirectory;
    s.probe = opt.probe;
    s.external=opt.externalPresentation();
    s.requestSR = opt.upscaling!=DlssMode::Native || s.external;
    s.fsr=opt.fsr;
    s.fsrGeneration=opt.fsrGeneration;
    s.reflex=opt.reflex;
    if(s.external&&!opt.needsNvidia()){
        s.enabled=s.fsr!=FsrMode::Off;
        return;
    }
    s.multiplier = opt.multiplier;
    const auto folder = std::filesystem::absolute(opt.shaderDirectory).parent_path()/"Streamline";
    const auto file = folder/"sl.interposer.dll";
    if (!sl::security::verifyEmbeddedSignature(file.c_str())) {
        throw std::runtime_error("Streamline signature check failed");
    }
    s.module = LoadLibraryExW(file.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!s.module) throw std::runtime_error("Cannot load signed Streamline interposer");
    s.shutdown = s.symbol<PFun_slShutdown>("slShutdown");
    s.pluginPath = folder.native();
    s.root = s.pluginPath.c_str();
    sl::Preferences prefs{};
    prefs.logMessageCallback = [](sl::LogType type,const char* message) {
        if (type==sl::LogType::eError || type==sl::LogType::eWarn || std::strstr(message,"shouldInterpolate") ||
            std::strstr(message,"interpolation state changed"))
            std::fprintf(stderr,"Streamline: %s\n",message);
    };
    prefs.pathsToPlugins = &s.root;
    prefs.numPathsToPlugins = 1;
    prefs.engine = sl::EngineType::eCustom;
    prefs.engineVersion = "0.3.0";
    prefs.projectId = "e67637ed-0715-4c53-a7ef-5d78c6a56837";
    prefs.renderAPI = s.external ? sl::RenderAPI::eD3D12 : sl::RenderAPI::eVulkan;
    prefs.flags = sl::PreferenceFlags::eUseManualHooking | sl::PreferenceFlags::eUseFrameBasedResourceTagging |
                  sl::PreferenceFlags::eDisableCLStateTracking;
    if(s.external){
        prefs.flags |= sl::PreferenceFlags::eUseDXGIFactoryProxy;
        s.features[2]=sl::kFeatureReflex;
        s.features[3]=sl::kFeaturePCL;
    }
    prefs.featuresToLoad = s.features;
    prefs.numFeaturesToLoad = s.external?4u:s.probe?5u:1u;
    checked(s.symbol<PFun_slInit>("slInit")(prefs,sl::kSDKVersion),"slInit");
    s.initialized = true;
    const auto req = s.symbol<PFun_slGetFeatureRequirements>("slGetFeatureRequirements");
    if (s.requestSR) checked(req(sl::kFeatureDLSS,s.requirements),"DLSS requirements");
    if(s.multiplier>1){
        sl::FeatureRequirements fg{},reflex{};
        checked(req(sl::kFeatureDLSS_G,fg),"DLSS-G requirements");
        checked(req(sl::kFeatureReflex,reflex),"Reflex requirements");
    }
    if (s.requestSR) mode(opt.upscaling);
    s.settings.colorBuffersHDR = sl::Boolean::eTrue;
    s.settings.useAutoExposure = sl::Boolean::eTrue;
}

bool PresentationSession::supportsSR() const { return impl_ && impl_->requestSR; }
void PresentationSession::mode(DlssMode method) {
    if (!supportsSR()) return;
    auto& s=*impl_;
    s.enabled = method!=DlssMode::Native || s.fsr!=FsrMode::Off;
    switch (method) {
    case DlssMode::DLAA: s.settings.mode=sl::DLSSMode::eDLAA; break;
    case DlssMode::Quality: s.settings.mode=sl::DLSSMode::eMaxQuality; break;
    case DlssMode::Balanced: s.settings.mode=sl::DLSSMode::eBalanced; break;
    case DlssMode::Performance: s.settings.mode=sl::DLSSMode::eMaxPerformance; break;
    default: break;
    }
}

void PresentationSession::instanceExtensions(std::vector<const char*>& list) {
    if(!impl_ || impl_->external)return;
    const auto& req=impl_->requirements;
    addExtensions(list,req.vkNumInstanceExtensions,req.vkInstanceExtensions);
}

bool PresentationSession::select(vk::PhysicalDevice gpu,std::vector<const char*>& extensions) {
    if (!impl_) return false;
    auto& s = *impl_;
    // On hybrid laptops SL may report support from a different adapter.
    // Never pass NVIDIA-only requirements to another vendor's vkCreateDevice.
    if (s.module && gpu.getProperties().vendorID != 0x10de) {
        if (s.probe && !s.requestSR && s.multiplier==1) {
            s.log->info("Streamline unavailable on the selected adapter");
            return false;
        }
        throw std::runtime_error("Selected adapter does not support NVIDIA DLSS");
    }
    sl::AdapterInfo adapter{};
    adapter.vkPhysicalDevice = static_cast<VkPhysicalDevice>(gpu);
    const auto support = s.module?s.symbol<PFun_slIsFeatureSupported>("slIsFeatureSupported"):nullptr;
    if(s.external){
        auto props=gpu.getProperties2<vk::PhysicalDeviceProperties2,vk::PhysicalDeviceIDProperties>();
        auto& id=props.get<vk::PhysicalDeviceIDProperties>();
        if(!id.deviceLUIDValid)throw std::runtime_error("Missing Vulkan adapter LUID");
        adapter.vkPhysicalDevice=nullptr;
        adapter.deviceLUID=id.deviceLUID.data();
        adapter.deviceLUIDSizeInBytes=VK_LUID_SIZE;
        if(support){
            s.supportsGeneration=support(sl::kFeatureDLSS_G,adapter)==sl::Result::eOk;
            if(s.multiplier>1&&!s.supportsGeneration)throw std::runtime_error("DLSS Frame Generation unavailable");
            checked(support(sl::kFeatureReflex,adapter),"Reflex adapter support");
            checked(support(sl::kFeatureDLSS,adapter),"DLSS adapter support");
        }
        auto available=gpu.enumerateDeviceExtensionProperties();
        for(auto name:{VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME,VK_KHR_EXTERNAL_SEMAPHORE_WIN32_EXTENSION_NAME}){
            if(std::ranges::none_of(available,[&](const auto& e){return std::string_view(e.extensionName.data())==name;}))
                throw std::runtime_error(std::string("Missing GPU sharing extension ")+name);
            extensions.push_back(name);
        }
        return true;
    }
    if (s.probe) {
        for (auto [id,name] : {std::pair{sl::kFeatureDLSS,"Super Resolution / DLAA"},
                              {sl::kFeatureDLSS_G,"Frame Generation"},{sl::kFeatureDLSS_RR,"Ray Reconstruction"},
                              {sl::kFeatureReflex,"Reflex"}}) {
            const auto status = support(id,adapter);
            s.log->info("Streamline {} | adapter support: {} | code {}",name,status==sl::Result::eOk,int(status));
        }
        s.log->info("DLSS 5 NR | public SDK has feature ID {}, no sl.dlss_nr plug-in in this build",
                    sl::kFeatureDLSS_NR);
        if(!s.requestSR)return false;
    }
    if (s.requestSR) checked(support(sl::kFeatureDLSS,adapter),"DLSS adapter support");
    const auto& req = s.requirements;
    if (req.vkNumComputeQueuesRequired || req.vkNumGraphicsQueuesRequired || req.vkNumOpticalFlowQueuesRequired)
        throw std::runtime_error("Unexpected additional queues for Super Resolution");
    addExtensions(extensions,req.vkNumDeviceExtensions,req.vkDeviceExtensions);
    if (s.requestSR) {
        const auto available = gpu.enumerateDeviceExtensionProperties();
        for (const auto* name : extensions) {
            if (std::ranges::none_of(available,[&](const auto& e){return std::string_view(e.extensionName.data())==name;}))
                throw std::runtime_error(std::string("Missing Vulkan extension for DLSS: ")+name);
        }
    }
    return true;
}

namespace {
// The driver's latency code keeps function pointers from the first device it
// is attached to, and calls them when it is attached to the next one. With a
// layer loaded they lead into the layer, which the loader unloads with the
// last instance. So the drivers and layers stay loaded.
void keepVulkanLoaded() {
    std::vector<HMODULE> modules(1024);
    DWORD bytes{};
    if (!K32EnumProcessModules(GetCurrentProcess(),modules.data(),DWORD(modules.size()*sizeof(HMODULE)),&bytes)) return;
    modules.resize(std::min(modules.size(),size_t(bytes)/sizeof(HMODULE)));
    for (const auto module : modules) {
        if (!GetProcAddress(module,"vk_icdGetInstanceProcAddr") && !GetProcAddress(module,"vkNegotiateLoaderLayerInterfaceVersion")) continue;
        HMODULE kept{};
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,reinterpret_cast<LPCWSTR>(module),&kept);
    }
}
} // namespace

void PresentationSession::attach(Context& ctx,Window& window) {
    auto& s = *impl_;
    if(s.external){
        if(!s.module){
            s.dx=std::make_unique<DxPresenter>(ctx,window,GenerationApi{},s.shaderPath);
            return;
        }
        GenerationApi api{s.symbol<PFun_slUpgradeInterface>("slUpgradeInterface"),
            s.symbol<PFun_slSetD3DDevice>("slSetD3DDevice"),s.symbol<PFun_slSetTagForFrame>("slSetTagForFrame"),
            s.symbol<PFun_slEvaluateFeature>("slEvaluateFeature"),s.symbol<PFun_slGetFeatureFunction>("slGetFeatureFunction")};
        s.dx=std::make_unique<DxPresenter>(ctx,window,api,s.shaderPath);
    }else{
        sl::VulkanInfo vkInfo{};
        vkInfo.instance=*ctx.instance;
        vkInfo.device=*ctx.device;
        vkInfo.physicalDevice=ctx.gpu;
        vkInfo.graphicsQueueFamily=vkInfo.computeQueueFamily=ctx.graphicsFamily;
        keepVulkanLoaded();
        checked(s.symbol<PFun_slSetVulkanInfo>("slSetVulkanInfo")(vkInfo),"slSetVulkanInfo");
    }
    s.getToken = s.symbol<PFun_slGetNewFrameToken>("slGetNewFrameToken");
    s.setConstants = s.symbol<PFun_slSetConstants>("slSetConstants");
    s.tag = s.symbol<PFun_slSetTagForFrame>("slSetTagForFrame");
    s.evaluate = s.symbol<PFun_slEvaluateFeature>("slEvaluateFeature");
    s.freeResources = s.symbol<PFun_slFreeResources>("slFreeResources");
    if (s.requestSR) {
        s.optimal = s.feature<PFun_slDLSSGetOptimalSettings>(sl::kFeatureDLSS,"slDLSSGetOptimalSettings");
        s.setOptions = s.feature<PFun_slDLSSSetOptions>(sl::kFeatureDLSS,"slDLSSSetOptions");
    }
    if(!s.dx){
        // Even SR-only frames must advance sl.common's resource lifetime tracker.
        const auto getDevice = s.symbol<std::remove_pointer_t<PFN_vkGetDeviceProcAddr>>("vkGetDeviceProcAddr");
        auto present = reinterpret_cast<PFN_vkQueuePresentKHR>(getDevice(*ctx.device,"vkQueuePresentKHR"));
        if (!present) throw std::runtime_error("Cannot register Streamline presentation");
        wsi.present = present;
        return;
    }
    if(s.supportsGeneration){
    s.getState=s.feature<PFun_slDLSSGGetState>(sl::kFeatureDLSS_G,"slDLSSGGetState");
    s.setGeneration=s.feature<PFun_slDLSSGSetOptions>(sl::kFeatureDLSS_G,"slDLSSGSetOptions");
    sl::DLSSGState state{};
    checked(s.getState(s.viewport,state,nullptr),"slDLSSGGetState");
    s.maxGenerated=state.numFramesToGenerateMax;
    s.log->info("DLSS-G runtime | max generated {} | max multiplier {}x | Dynamic MFG {} | min dimension {}",
                s.maxGenerated,1+s.maxGenerated,state.bIsDynamicMFGSupported==sl::Boolean::eTrue,state.minWidthOrHeight);
    s.minSize=state.minWidthOrHeight;
    if (s.multiplier-1>s.maxGenerated)
        throw std::runtime_error("Requested FG multiplier exceeds this adapter's limit of " +
                                 std::to_string(1+s.maxGenerated) + "x");
    }
    s.sleep=s.feature<PFun_slReflexSleep>(sl::kFeatureReflex,"slReflexSleep");
    s.marker=s.feature<PFun_slPCLSetMarker>(sl::kFeaturePCL,"slPCLSetMarker");

}

bool PresentationSession::active() const { return impl_ && impl_->enabled; }
bool PresentationSession::compatible(const RendererOptions& opt) const {
    if(opt.probe || (opt.externalPresentation()&&!generationRequested()))return false;
    if(opt.needsNvidia()&&(!impl_||!impl_->module))return false;
    return opt.upscaling==DlssMode::Native||supportsSR();
}
bool PresentationSession::fsrActive() const {return impl_&&impl_->fsr!=FsrMode::Off;}
void PresentationSession::updateOptions(const RendererOptions& opt){
    if(!impl_)return;
    if(!opt.multiplier || opt.multiplier-1>impl_->maxGenerated)throw std::runtime_error("Unsupported DLSS-G multiplier");
    impl_->multiplier=opt.multiplier;
    impl_->fsr=opt.fsr;
    impl_->fsrGeneration=opt.fsrGeneration;
    impl_->reflex=opt.reflex;
    mode(opt.upscaling);
}
bool PresentationSession::generationRequested() const {return impl_ && bool(impl_->dx);}
uint64_t PresentationSession::presentedFrames() const {return impl_?impl_->presented:0;}
uint64_t PresentationSession::renderedFrames() const {return impl_?impl_->rendered:0;}
void PresentationSession::reload(const std::filesystem::path& directory){
    if(generationRequested())impl_->dx->reload(directory);
}
void PresentationSession::createPresenter(vk::Extent2D size,vk::Extent2D render,DisplayOutput mode) {
    auto& s=*impl_;
    if(s.multiplier>1 && std::min(size.width,size.height)<s.minSize)throw std::runtime_error("Output too small for DLSS-G");
    sl::DLSSGOptions options{};
    options.mode=s.multiplier>1?sl::DLSSGMode::eOn:sl::DLSSGMode::eOff;
    options.enableUserInterfaceRecomposition=sl::Boolean::eTrue;
    options.flags=sl::DLSSGFlags::eRetainResourcesWhenOff;
    options.numFramesToGenerate=std::max(1u,s.multiplier-1);
    if(s.module){
        sl::ReflexOptions low{};
        low.mode=s.reflex==LatencyMode::Boost?sl::ReflexMode::eLowLatencyWithBoost:
            s.reflex==LatencyMode::On||s.multiplier>1?sl::ReflexMode::eLowLatency:sl::ReflexMode::eOff;
        checked(s.feature<PFun_slReflexSetOptions>(sl::kFeatureReflex,"slReflexSetOptions")(low),"slReflexSetOptions");
        s.log->info("Reflex mode: {}",low.mode==sl::ReflexMode::eOff?"off":low.mode==sl::ReflexMode::eLowLatency?"on":"on + boost");
    }
    s.dx->create(size,render,mode,options,fsrActive(),s.fsrGeneration);
    s.rendered=0;s.presented=0;
    if(s.multiplier==1){
        s.log->info("Frame generation {} | new DXGI swapchain",s.fsrGeneration?"FSR 2x":"off");
        return;
    }
    // Arm generation only on the first gameplay frame. The startup logos,
    // menu and load screen must never enter interpolation history.
    s.pending=options;
    s.log->info("DXGI DLSS-G {}x + Reflex ready, render {}x{}, display {}x{}",s.multiplier,
                render.width,render.height,size.width,size.height);
}

void PresentationSession::beginInput() {
    if (!impl_ || !impl_->sleep || impl_->token) return;
    auto& s=*impl_;
    ++s.seq;
    checked(s.getToken(s.token,&s.seq),"Reflex frame token");
    checked(s.sleep(*s.token),"slReflexSleep");
    checked(s.marker(sl::PCLMarker::eSimulationStart,*s.token),"Reflex simulation start");
}
void PresentationSession::beginRendering(bool interpolateScene) {
    if (!impl_ || !impl_->dx) return;
    auto& s=*impl_;
    const bool allow=interpolateScene && (s.fsrGeneration || (s.multiplier>1&&!s.waitForPresent));
    s.resuming=allow&&!s.interpolating;
    if(allow!=s.interpolating){
        s.log->info("Interpolation {} | {}",allow?"resumed":"paused",allow?"gameplay":"native UI");
        s.interpolating=allow;
    }
    if (!s.sleep) return;
    if (!impl_->token) beginInput();
    if(s.multiplier>1 && allow && !s.fgConfigured){
        sl::DLSSGState discard{};
        checked(s.getState(s.viewport,discard,nullptr),"Clear native frame counters");
        checked(s.setGeneration(s.viewport,s.pending),"Start DLSS-G gameplay");
        s.fgConfigured=true;
    }else if(!allow && s.fgConfigured){
        sl::DLSSGOptions off{};
        off.flags=sl::DLSSGFlags::eRetainResourcesWhenOff;
        checked(s.setGeneration(s.viewport,off),"Pause DLSS-G for interface");
        s.fgConfigured=false;
    }
    checked(s.marker(sl::PCLMarker::eSimulationEnd,*s.token),"Reflex simulation end");
    checked(s.marker(sl::PCLMarker::eRenderSubmitStart,*s.token),"Reflex submit start");
}
void PresentationSession::beginPresent() {
    if (!impl_ || !impl_->token) return;
    auto& s=*impl_;
    checked(s.marker(sl::PCLMarker::eRenderSubmitEnd,*s.token),"Reflex submit end");
    checked(s.marker(sl::PCLMarker::ePresentStart,*s.token),"Reflex present start");
}
void PresentationSession::endPresent() {
    if (!impl_ || !impl_->token) return;
    auto& s=*impl_;
    checked(s.marker(sl::PCLMarker::ePresentEnd,*s.token),"Reflex present end");
    s.token=nullptr;
    if(!s.fgConfigured)return;
    sl::DLSSGState state{};
    checked(s.getState(s.viewport,state,nullptr),"Frame generation counters");
    s.presented+=state.numFramesActuallyPresented;
    ++s.rendered;
    if (s.rendered==1 || s.rendered%240==0)
        s.log->info("DLSS-G status {} | base {} | SDK presented {}",uint32_t(state.status),s.rendered,s.presented);
    if (state.status!=sl::DLSSGStatus::eOk && s.rendered>8)
        throw std::runtime_error("DLSS-G unavailable. Status " + std::to_string(uint32_t(state.status)));
}

vk::Extent2D PresentationSession::configure(vk::Extent2D output) {
    if (!active()) return output;
    auto& s = *impl_;
    if(fsrActive()){
        const float ratio=s.fsr==FsrMode::Quality?1.5f:s.fsr==FsrMode::Balanced?1.7f:
            s.fsr==FsrMode::Performance?2.f:s.fsr==FsrMode::UltraPerformance?3.f:1.f;
        const vk::Extent2D result{uint32_t(output.width/ratio+.5f),uint32_t(output.height/ratio+.5f)};
        s.log->info("AMD FSR | input {}x{} | output {}x{}",result.width,result.height,output.width,output.height);
        return result;
    }
    s.settings.outputWidth = output.width;
    s.settings.outputHeight = output.height;
    sl::DLSSOptimalSettings recommended{};
    checked(s.optimal(s.settings,recommended),"slDLSSGetOptimalSettings");
    if (!recommended.optimalRenderWidth || !recommended.optimalRenderHeight ||
        recommended.optimalRenderWidth>output.width || recommended.optimalRenderHeight>output.height) {
        throw std::runtime_error("DLSS has no valid input resolution for this viewport");
    }
    checked(s.setOptions(s.viewport,s.settings),"slDLSSSetOptions");
    s.log->info("Streamline DLSS | input {}x{} | output {}x{} | HDR auto exposure",
        recommended.optimalRenderWidth,recommended.optimalRenderHeight,output.width,output.height);
    return {recommended.optimalRenderWidth,recommended.optimalRenderHeight};
}

void PresentationSession::evaluate(vk::CommandBuffer cmd,const FrameResources& frame) {
    auto& s = *impl_;
    if(!s.module)return;
    const auto& data = frame.temporal;
    const auto& view = frame.view;
    sl::FrameToken* token=s.token;
    if (!token) checked(s.getToken(token,&data.number),"slGetNewFrameToken");
    sl::Constants c{};
    c.cameraViewToClip = rows(view.projection);
    c.clipToCameraView = rows(glm::inverse(view.projection));
    c.clipToPrevClip = rows(data.clipToPrevious);
    c.prevClipToClip = rows(glm::inverse(data.clipToPrevious));
    c.jitterOffset = {data.jitterPixels.x,data.jitterPixels.y};
    const auto size = frame.hdr.size;
    c.mvecScale = {1.0f/float(size.width),1.0f/float(size.height)};
    c.cameraPinholeOffset = {0,0};
    c.cameraPos = {view.eye.x,view.eye.y,view.eye.z};
    const glm::mat4 world = glm::inverse(view.cameraView);
    c.cameraRight = {world[0].x,world[0].y,world[0].z};
    c.cameraUp = {world[1].x,world[1].y,world[1].z};
    c.cameraFwd = {-world[2].x,-world[2].y,-world[2].z};
    c.cameraNear = view.nearPlane;
    c.cameraFar = view.farPlane;
    c.cameraFOV = view.fov;
    c.cameraAspectRatio = float(frame.hudless.size.width)/float(frame.hudless.size.height);
    c.depthInverted = view.projection[2][2]>0.f ? sl::Boolean::eTrue : sl::Boolean::eFalse;
    c.cameraMotionIncluded = sl::Boolean::eTrue;
    c.motionVectors3D = sl::Boolean::eFalse;
    c.motionVectorsJittered = sl::Boolean::eFalse;
    c.reset = (data.reset || s.resuming) ? sl::Boolean::eTrue : sl::Boolean::eFalse;
    checked(s.setConstants(c,*token,s.viewport),"slSetConstants");
    if (!s.enabled || s.dx) return;
    auto color = describe(frame.hdr), depth = describe(frame.depth);
    auto vectors = describe(frame.motion), output = describe(frame.upscaled);
    const sl::Extent src{0,0,size.width,size.height}, dst{0,0,output.width,output.height};
    // Inputs and output live in a fenced per-frame slot. No volatile copies.
    constexpr auto life = sl::ResourceLifecycle::eValidUntilPresent;
    const sl::ResourceTag tags[] = {
        {&color,sl::kBufferTypeScalingInputColor,life,&src},
        {&depth,sl::kBufferTypeDepth,life,&src},
        {&vectors,sl::kBufferTypeMotionVectors,life,&src},
        {&output,sl::kBufferTypeScalingOutputColor,life,&dst}
    };
    auto* native = reinterpret_cast<sl::CommandBuffer*>(static_cast<VkCommandBuffer>(cmd));
    checked(s.tag(*token,s.viewport,tags,4,native),"slSetTagForFrame");
    const sl::BaseStructure* inputs[]{&s.viewport};
    checked(s.evaluate(sl::kFeatureDLSS,*token,inputs,1,native),"slEvaluateFeature(DLSS)");
    if (!s.allocated) s.log->info("Streamline DLSS evaluation succeeded (frame {}, history reset {})",data.number,data.reset);
    s.allocated = true;
}

void PresentationSession::tagPresentation(vk::CommandBuffer cmd,uint32_t slot,const FrameResources& frame) {
    impl_->dx->transfer(cmd,slot,frame,impl_->interpolating,impl_->resuming);
}
void PresentationSession::submit(uint32_t slot,vk::CommandBuffer cmd,vk::Fence done,const char* capture){
    auto& s=*impl_;
    if(s.enabled&&!fsrActive())s.allocated=true;
    s.dx->submit(slot,cmd,done,s.token,s.viewport,s.enabled,capture!=nullptr);
    beginPresent();
    s.dx->present();
    endPresent();
    s.waitForPresent=false;
    if(s.fsrGeneration&&s.interpolating){
        ++s.rendered;
        s.presented=s.rendered+s.dx->generated();
        if(s.rendered==1||s.rendered%120==0)s.log->info("FSR base {} | successful generated frames {}",s.rendered,s.dx->generated());
    }
    if(capture)s.dx->save(capture);
}
void PresentationSession::stopGeneration(){
    if(impl_)impl_->interpolating=false;
    if (impl_ && impl_->fgConfigured) {
        auto& s=*impl_;
        sl::DLSSGOptions off{};
        const auto result = s.setGeneration(s.viewport,off);
        s.log->info("DLSS-G stopped ({}) | base {} | SDK presented {}",int(result),s.rendered,s.presented);
        s.fgConfigured=false;
        s.waitForPresent=true;
    }
}
void PresentationSession::release(){
    stopGeneration();
    if(generationRequested())impl_->dx->idle();
    if (active() && impl_->allocated) {
        const auto status = impl_->freeResources(sl::kFeatureDLSS,impl_->viewport);
        if (status != sl::Result::eOk) impl_->log->warn("slFreeResources: {}",int(status));
        impl_->allocated = false;
    }
    if(generationRequested())impl_->dx->reset();
}
#else
struct PresentationSession::Impl {};
PresentationSession::PresentationSession() = default;
PresentationSession::~PresentationSession() = default;
void PresentationSession::initialize(const RendererOptions& opt,spdlog::logger& log) {
    if (opt.probe) log.info("Streamline is only available on Windows x64");
    if (opt.upscaling!=DlssMode::Native || opt.externalPresentation())
        throw std::runtime_error("DLSS requires Windows x64 and a supported NVIDIA adapter");
}
void PresentationSession::instanceExtensions(std::vector<const char*>&) {}
bool PresentationSession::select(vk::PhysicalDevice,std::vector<const char*>&) { return false; }

bool PresentationSession::generationRequested() const {return false;}
void PresentationSession::createPresenter(vk::Extent2D,vk::Extent2D,DisplayOutput) {}
void PresentationSession::reload(const std::filesystem::path&) {}
void PresentationSession::submit(uint32_t,vk::CommandBuffer,vk::Fence,const char*) {}
void PresentationSession::stopGeneration() {}
uint64_t PresentationSession::renderedFrames() const {return 0;}
uint64_t PresentationSession::presentedFrames() const {return 0;}
void PresentationSession::beginInput() {}
void PresentationSession::beginRendering(bool) {}
void PresentationSession::beginPresent() {}
void PresentationSession::endPresent() {}
void PresentationSession::tagPresentation(vk::CommandBuffer,uint32_t,const FrameResources&) {}
void PresentationSession::attach(Context&,Window&) {}
bool PresentationSession::active() const { return false; }
bool PresentationSession::supportsSR() const { return false; }
void PresentationSession::mode(DlssMode) {}
bool PresentationSession::compatible(const RendererOptions& opt)const{return !opt.externalPresentation()&&opt.upscaling==DlssMode::Native;}
bool PresentationSession::fsrActive() const{return false;}
void PresentationSession::updateOptions(const RendererOptions&) {}
vk::Extent2D PresentationSession::configure(vk::Extent2D size) {return size;}
void PresentationSession::evaluate(vk::CommandBuffer,const FrameResources&) {throw std::logic_error("DLSS unavailable");}
void PresentationSession::release() {}
#endif

} // namespace be::vulkan
