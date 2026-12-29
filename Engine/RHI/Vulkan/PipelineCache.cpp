#include "RHI/Vulkan/Context.hpp"
#include "Platform/Paths.hpp"
#include "Environment/CloudField.hpp"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <random>

namespace be::vulkan {
namespace {
constexpr size_t MaxCache=32u<<20;
constexpr size_t Prefix=16;
constexpr uint32_t Format=0x01434542; // BEC, version 1
// Accidental truncation/corruption check. Driver-private bytes stay opaque.
uint32_t checksum(std::string_view bytes){
    uint32_t h=2166136261u;
    for(unsigned char b:bytes)h=(h^b)*16777619u;
    return h;
}
uint32_t word(std::string_view s,size_t offset){
    uint32_t value{};
    std::memcpy(&value,s.data()+offset,sizeof(value));
    return value;
}
bool matches(std::string_view file,const vk::PhysicalDeviceProperties& gpu){
    if(file.size()<Prefix+32||word(file,0)!=Format||word(file,4)!=gpu.driverVersion||
       word(file,8)!=file.size()-Prefix)return false;
    const auto data=file.substr(Prefix);
    return word(data,0)==32&&word(data,4)==VK_PIPELINE_CACHE_HEADER_VERSION_ONE&&
           word(data,8)==gpu.vendorID&&word(data,12)==gpu.deviceID&&
           std::memcmp(data.data()+16,gpu.pipelineCacheUUID.data(),VK_UUID_SIZE)==0&&
           word(file,12)==checksum(data);
}
// Per-process staging paths keep concurrent writers from truncating a
// sibling's temporary file. Readers see a complete old or new snapshot.
void publish(const std::filesystem::path& path,std::string_view data){
    std::filesystem::create_directories(path.parent_path());
    auto temp=path;
    temp+="."+std::to_string(std::random_device{}())+".new";
    writeFileReplacing(temp,data);
    std::error_code ec;
    std::filesystem::rename(temp,path,ec);
    if(ec){
        std::error_code ignored;
        std::filesystem::remove(temp,ignored);
        throw std::system_error(ec,"Publish renderer cache");
    }
}
} // namespace

std::span<const uint8_t> PipelineCache::cloudField(std::string& storage) const {
    // Immutable, tiled RGBA volume with a complete mip pyramid. Increment
    // the asset version when changing the lattice seeds or mip algorithm.
    if(path_.empty())return cloudFieldTexels();
    constexpr size_t n=CloudFieldSize;
    constexpr size_t size=(n*n*n*8-1)/7*4;
    const auto path=path_.parent_path()/"cloud-field-v1.bin";
    try{
        if(std::filesystem::exists(path)){
            storage=readFile(path,size+4);
            if(storage.size()==size+4&&word(storage,size)==checksum(std::string_view(storage).substr(0,size)))
                return {reinterpret_cast<const uint8_t*>(storage.data()),size};
            log_->info("Ignoring damaged cloud field");
        }
    }catch(const std::exception& e){log_->info("Cannot read cloud cache: {}",e.what());}
    storage.clear();
    const auto field=cloudFieldTexels();
    try{
        std::string payload(reinterpret_cast<const char*>(field.data()),field.size());
        const auto hash=checksum(payload);
        payload.append(reinterpret_cast<const char*>(&hash),sizeof(hash));
        publish(path,payload);
    }catch(const std::exception& e){log_->info("Cannot persist cloud cache: {}",e.what());}
    return field;
}

vk::UniquePipeline PipelineCache::graphics(const vk::GraphicsPipelineCreateInfo& info){
    const auto start=std::chrono::steady_clock::now();
    auto pipeline=device_.createGraphicsPipelineUnique(cache_.get(),info).value;
    graphicsMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
    ++graphicsCount;
    return pipeline;
}
vk::UniquePipeline PipelineCache::compute(const vk::ComputePipelineCreateInfo& info){
    const auto start=std::chrono::steady_clock::now();
    auto pipeline=device_.createComputePipelineUnique(cache_.get(),info).value;
    computeMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
    ++computeCount;
    return pipeline;
}

void PipelineCache::open(vk::Device device,const vk::PhysicalDeviceProperties& gpu,
                         const RendererOptions& options,spdlog::logger& log){
    device_=device;
    driver_=gpu.driverVersion;
    log_=&log;
    const auto start=std::chrono::steady_clock::now();
    if(options.persistPipelineCache){
        try{
            const auto dir=options.pipelineCacheDirectory.empty()?prefPath("Vulkan"):options.pipelineCacheDirectory;
            path_=dir/("pipelines-"+std::to_string(gpu.vendorID)+"-"+std::to_string(gpu.deviceID)+
                       "-"+std::to_string(sizeof(void*)*8)+".bin");
            if(std::filesystem::exists(path_)){
                const auto bytes=readFile(path_,MaxCache+Prefix);
                if(matches(bytes,gpu)){
                    vk::PipelineCacheCreateInfo info({},bytes.size()-Prefix,bytes.data()+Prefix);
                    cache_=device.createPipelineCacheUnique(info);
                    loaded_=bytes.size()-Prefix;
                    previous_=word(bytes,12);
                }else log.info("Ignoring incompatible or damaged Vulkan pipeline cache");
            }
        }catch(const std::exception& e){log.info("Ignoring unavailable Vulkan pipeline cache: {}",e.what());}
    }
    if(!cache_){
        try{cache_=device.createPipelineCacheUnique({});}
        catch(const std::exception& e){log.info("Pipeline cache disabled: {}",e.what());}
    }
    log.info("Pipeline cache | {} input bytes | {:.2f} ms | driver {}",loaded_,
             std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count(),driver_);
}

PipelineCache::~PipelineCache(){
    if(!cache_||path_.empty())return;
    // All pipelines are gone and the device is still alive. No disk I/O
    // or querying of the driver's cache occurs during a frame.
    try{
        size_t size{};
        if(vkGetPipelineCacheData(device_,*cache_,&size,nullptr)!=VK_SUCCESS||size<32||size>MaxCache)return;
        std::string file(size+Prefix,'\0');
        if(vkGetPipelineCacheData(device_,*cache_,&size,file.data()+Prefix)!=VK_SUCCESS||size<32)return;
        file.resize(size+Prefix);
        const auto hash=checksum(std::string_view(file).substr(Prefix));
        if(size==loaded_&&hash==previous_)return;
        const uint32_t prefix[]={Format,driver_,uint32_t(size),hash};
        std::memcpy(file.data(),prefix,Prefix);
        publish(path_,file);
    }catch(const std::exception& e){log_->info("Cannot persist Vulkan pipeline cache: {}",e.what());}
}
} // namespace be::vulkan
