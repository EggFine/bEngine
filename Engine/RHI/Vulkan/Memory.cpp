#include "RHI/Vulkan/Memory.hpp"
#include "Core/File.hpp"

#include <SDL3/SDL.h>
#include <glm/gtc/packing.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <map>
#include <stdexcept>

namespace be::vulkan {

Buffer::Buffer(Context& ctx, vk::DeviceSize bytes, vk::BufferUsageFlags usage, Access access)
    : allocator_(ctx.allocator.get()), capacity_(bytes) {
    vk::BufferCreateInfo info({}, bytes, usage);
    VmaAllocationCreateInfo memoryInfo{};
    memoryInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    if (access != Access::Device) {
        memoryInfo.usage = access == Access::Stream ? VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE : VMA_MEMORY_USAGE_AUTO_PREFER_HOST;
        memoryInfo.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT |
            (access == Access::Readback ? VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT :
                                          VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
    }
    // Large buffers get memory of their own, so freeing one returns it at
    // once instead of leaving an empty block the allocator keeps.
    if (bytes >= (vk::DeviceSize(16) << 20)) memoryInfo.flags |= VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
    VmaAllocationInfo result{};
    check(vmaCreateBuffer(allocator_, &static_cast<const VkBufferCreateInfo&>(info), &memoryInfo,
                          &buffer_, &memory_, &result), "Create buffer");
    mapped_ = result.pMappedData;
}

Buffer::~Buffer() {
    vmaDestroyBuffer(allocator_, buffer_, memory_);
}

void Buffer::write(const void* data, size_t bytes, size_t offset) {
    if (!mapped_ || offset > capacity_ || bytes > capacity_ - offset)
        throw std::out_of_range("Mapped buffer write outside allocation");
    std::memcpy(static_cast<std::byte*>(mapped_) + offset, data, bytes);
    check(vmaFlushAllocation(allocator_, memory_, offset, bytes), "Flush staging buffer");
}

void Buffer::read(void* out, size_t bytes) const {
    if (!mapped_ || bytes > capacity_) throw std::out_of_range("Mapped buffer read outside allocation");
    check(vmaInvalidateAllocation(allocator_, memory_, 0, bytes), "Invalidate readback buffer");
    std::memcpy(out, mapped_, bytes);
}

float Buffer::savePng(vk::Extent2D size, vk::Format format, const char* path) const {
    check(vmaInvalidateAllocation(allocator_, memory_, 0, VK_WHOLE_SIZE), "Invalidate readback memory");
    return saveFramePng(mapped_,size,format,path);
}

float saveFramePng(void* pixels,vk::Extent2D size,vk::Format format,const char* path) {
    // PNG captures are SDR previews. Decode the actual presentation buffer
    // before converting it. This does not change pixels delivered to the display.
    const bool linear=format==vk::Format::eR16G16B16A16Sfloat;
    const bool pq=format==vk::Format::eA2B10G10R10UnormPack32 || format==vk::Format::eA2R10G10B10UnormPack32;
    float peak=0;
    std::vector<uint8_t> preview;
    if(linear || pq){
        std::array<float,1024> lookup{};
        for(unsigned i=0;i<lookup.size();++i){
            const double y=std::pow(i/1023.,32./2523.);
            lookup[i]=float(10000.*std::pow(std::max(y-3424./4096.,0.)/(2413./128.-2392./128.*y),16384./2610.));
        }
        preview.resize(size_t(size.width)*size.height*4,255);
        std::array<uint32_t,4097> histogram{};
        for(size_t i=0;i<preview.size()/4;++i){
            glm::vec3 c;
            if(linear){
                const auto* p=static_cast<const uint16_t*>(pixels)+i*4;
                for(int j=0;j<3;j++)c[j]=80.f*glm::unpackHalf1x16(p[j]);
            }else{
                const auto p=static_cast<const uint32_t*>(pixels)[i];
                glm::vec3 wide{lookup[p&1023],lookup[(p>>10)&1023],lookup[(p>>20)&1023]};
                if(format==vk::Format::eA2R10G10B10UnormPack32)std::swap(wide.x,wide.z);
                c={glm::dot(wide,{1.66049f,-.58764f,-.07285f}),glm::dot(wide,{-.12455f,1.13290f,-.00835f}),
                   glm::dot(wide,{-.01815f,-.10058f,1.11873f})};
            }
            const float nits=glm::dot(c,{.2126f,.7152f,.0722f});
            peak=std::max(peak,nits);
            ++histogram[size_t(std::clamp(nits+.5f,0.f,4096.f))];
            for(int j=0;j<3;++j){
                const float x=std::max(0.f,c[j])/203.f;
                preview[4*i+j]=uint8_t(255.f*std::pow(x<.75f?x:1.f-.25f/(4.f*x-2.f),1.f/2.2f)+.5f);
            }
        }
        auto percentile=[&](size_t percent){
            size_t total=0;
            for(size_t i=0;i<histogram.size();++i){
                total+=histogram[i];
                if(total*100>=percent*size.width*size.height)return i;
            }
            return histogram.size()-1;
        };
        std::fprintf(stderr,"HDR capture %s | P10 %zu | P50 %zu | P95 %zu nits\n",
                     path,percentile(10),percentile(50),percentile(95));
    }
    const bool bgra = format == vk::Format::eB8G8R8A8Srgb || format == vk::Format::eB8G8R8A8Unorm;
    std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> surface(
        SDL_CreateSurfaceFrom(static_cast<int>(size.width), static_cast<int>(size.height),
                                bgra ? SDL_PIXELFORMAT_BGRA32 : SDL_PIXELFORMAT_RGBA32, preview.empty()?pixels:preview.data(),
                              static_cast<int>(size.width) * 4), SDL_DestroySurface);
    if (!surface || !SDL_SavePNG(surface.get(), path)) {
        throw std::runtime_error(std::string("Save GPU frame: ") + SDL_GetError());
    }
    return peak;
}

void upload(Context& ctx, const std::function<void(vk::CommandBuffer)>& record) {
    auto pool = ctx.device->createCommandPoolUnique({vk::CommandPoolCreateFlagBits::eTransient, ctx.graphicsFamily});
    auto cmd = ctx.device->allocateCommandBuffers({*pool, vk::CommandBufferLevel::ePrimary, 1}).front();
    cmd.begin({vk::CommandBufferUsageFlagBits::eOneTimeSubmit});
    record(cmd);
    cmd.end();
    vk::CommandBufferSubmitInfo work(cmd);
    ctx.graphics.submit2(vk::SubmitInfo2{}.setCommandBufferInfos(work));
    ctx.graphics.waitIdle();
}

std::unique_ptr<Buffer> uploadBuffer(Context& ctx, const void* data, vk::DeviceSize bytes, vk::BufferUsageFlags usage) {
    bytes=std::max<vk::DeviceSize>(bytes,16);
    Buffer staging(ctx,bytes,vk::BufferUsageFlagBits::eTransferSrc,Access::Upload);
    if(data)staging.write(data,size_t(bytes));
    auto gpu=std::make_unique<Buffer>(ctx,bytes,usage|vk::BufferUsageFlagBits::eTransferDst,Access::Device);
    upload(ctx,[&](vk::CommandBuffer cmd){
        cmd.copyBuffer(staging.handle(),gpu->handle(),vk::BufferCopy(0,0,bytes));
        vk::MemoryBarrier2 barrier(vk::PipelineStageFlagBits2::eCopy,vk::AccessFlagBits2::eTransferWrite,
                                   vk::PipelineStageFlagBits2::eAllCommands,vk::AccessFlagBits2::eMemoryRead);
        cmd.pipelineBarrier2(vk::DependencyInfo{}.setMemoryBarriers(barrier));
    });
    return gpu;
}

namespace {
// A buffer replaced in a frame's flush is read by that frame's copy and by
// the frames before it, which have all finished once a frame two later begins.
constexpr uint64_t RetireFrames = 2;
}

DeviceTable::DeviceTable(Context& ctx, vk::BufferUsageFlags usage, vk::DeviceSize bytes, vk::DeviceSize reach)
    : ctx_(ctx), usage_(usage|vk::BufferUsageFlagBits::eTransferDst|vk::BufferUsageFlagBits::eTransferSrc),
      size_(std::max<vk::DeviceSize>(bytes,256)) {
    const auto limits=ctx_.gpu.getProperties2<vk::PhysicalDeviceProperties2,vk::PhysicalDeviceVulkan13Properties>();
    const auto most=std::min(limits.get<vk::PhysicalDeviceVulkan13Properties>().maxBufferSize,
                             limits.get<vk::PhysicalDeviceProperties2>().properties.limits.sparseAddressSpaceSize/16);
    // Sparse buffers cannot later grow beyond their virtual extent. A
    // truncated reservation can accept the first tiles and fail in the
    // middle of a route. Fall back to copy-on-grow for that entire table.
    if(ctx_.sparseBuffers&&reach>most)
        ctx_.log.info("Geometry uses growable buffers | requested {} sparse bytes | available {}",reach,most);
    if (ctx_.sparseBuffers && reach>=size_ && reach<=most) {
        using Flag=vk::BufferCreateFlagBits;
        sparse_=ctx_.device->createBufferUnique(vk::BufferCreateInfo(Flag::eSparseBinding|Flag::eSparseResidency,reach,usage_));
        const auto need=ctx_.device->getBufferMemoryRequirements(*sparse_);
        alignment_=need.alignment;
        memoryTypes_=need.memoryTypeBits;
        // Blocks of 32 MiB or the device's page, whichever is larger.
        block_=std::max<vk::DeviceSize>((vk::DeviceSize(32)<<20)/alignment_*alignment_,alignment_);
        reach_=reach/block_*block_;
        bound_=ctx_.device->createFenceUnique({});
        size_=0;
        bind(std::max<vk::DeviceSize>(bytes,256),true);
        return;
    }
    buffer_=std::make_unique<Buffer>(ctx_,size_,usage_,Access::Device);
}

DeviceTable::~DeviceTable() {
    if (pending_) settle(false);
    for(const auto& old:retired_)ctx_.deferredBytes-=old.bytes;
    sparse_.reset();
    for (auto block : blocks_) vmaFreeMemory(ctx_.allocator.get(),block);
}

// Binds blocks up to at least `bytes`. Binding waits behind the work
// already on the queue, so unless `wait` the table does not wait for it:
// the blocks are taken into use by a later reserve, once bound.
void DeviceTable::bind(vk::DeviceSize bytes, bool wait) {
    const auto target=std::min(reach_,(bytes+block_-1)/block_*block_);
    if (bytes>reach_) throw std::length_error("Device table past its reach");
    settle(!wait);
    const auto from=std::max(size_,pending_);
    if (target>from) {
        std::vector<vk::SparseMemoryBind> binds;
        for (auto at=from;at<target;at+=block_) {
            const VkMemoryRequirements need{block_,alignment_,memoryTypes_};
            // Memory of their own: freed blocks return it, and none is left over
            // in the allocator's larger blocks.
            VmaAllocationCreateInfo info{};
            info.requiredFlags=VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
            info.flags=VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
            VmaAllocation block{};
            VmaAllocationInfo where{};
            check(vmaAllocateMemory(ctx_.allocator.get(),&need,&info,&block,&where),"Allocate sparse block");
            blocks_.push_back(block);
            binds.emplace_back(at,block_,vk::DeviceMemory(where.deviceMemory),where.offset);
        }
        // An earlier binding still under way finishes first: one fence.
        if (pending_) settle(false);
        const vk::SparseBufferMemoryBindInfo buffer(*sparse_,binds);
        vk::BindSparseInfo info;
        info.setBufferBinds(buffer);
        ctx_.device->resetFences(*bound_);
        ctx_.graphics.bindSparse(info,*bound_);
        ctx_.sparseBytes+=target-from;
        pending_=target;
    }
    if (wait) settle(false);
}

// Takes finished bindings into use; waits for one under way unless `poll`.
void DeviceTable::settle(bool poll) {
    if (!pending_) return;
    if (poll && ctx_.device->getFenceStatus(*bound_)!=vk::Result::eSuccess) return;
    if (ctx_.device->waitForFences(*bound_,true,UINT64_MAX)!=vk::Result::eSuccess) throw std::runtime_error("Sparse binding failed");
    size_=std::max(size_,pending_);
    pending_=0;
}

void DeviceTable::prebind(vk::DeviceSize bytes) {
    if (!sparse_ || bytes<=std::max(size_,pending_)) return;
    // Speculation must not wait for the fence of an earlier binding.
    // A later growth will retry, or reserve() will wait when actually needed.
    settle(true);
    if (!pending_ && size_<reach_) bind(std::min(bytes,reach_),false);
}

void DeviceTable::reserve(vk::DeviceSize bytes) {
    if (bytes<=size_) return;
    if (sparse_) {
        if (bytes<=pending_) { settle(false); return; }
        bind(bytes,true);
        return;
    }
    const auto grown=std::max(bytes,size_+size_/2);
    auto next=std::make_unique<Buffer>(ctx_,grown,usage_,Access::Device);
    // Two growths before a flush copy straight from the oldest contents. The
    // buffer in between was never used by the GPU.
    if (!source_) { source_=std::move(buffer_); sourceSize_=size_; }
    buffer_=std::move(next);
    size_=grown;
}

void DeviceTable::write(vk::DeviceSize offset, const void* data, vk::DeviceSize bytes) {
    if (!bytes) return;
    if (offset>size_ || bytes>size_-offset) throw std::out_of_range("Device table write outside allocation");
    const auto from=vk::DeviceSize(bytes_.size());
    const auto* source=static_cast<const std::byte*>(data);
    // Repeated writes to exactly the same region before flush have no
    // intermediate reader. Keep only the final payload in staging.
    if(!ops_.empty()){
        const auto& op=ops_.back();
        if(!op.fill&&op.offset==offset&&op.bytes==bytes){
            std::memcpy(bytes_.data()+op.from,source,size_t(bytes));
            return;
        }
    }
    bytes_.insert(bytes_.end(),source,source+size_t(bytes));
    // Consecutive slots written in order become one copy.
    if (!ops_.empty()) {
        auto& last=ops_.back();
        if (!last.fill && last.offset+last.bytes==offset && last.from+last.bytes==from) { last.bytes+=bytes; return; }
    }
    ops_.push_back({offset,bytes,from,0,false});
}

void DeviceTable::fill(vk::DeviceSize offset, vk::DeviceSize bytes, uint32_t value) {
    if (!bytes) return;
    if (offset%4 || bytes%4 || offset>size_ || bytes>size_-offset) throw std::out_of_range("Device table fill outside allocation");
    if (!ops_.empty()) {
        auto& last=ops_.back();
        if (last.fill && last.value==value && last.offset+last.bytes==offset) { last.bytes+=bytes; return; }
    }
    ops_.push_back({offset,bytes,0,value,true});
}

void DeviceTable::uploadNow(vk::DeviceSize offset, const void* data, vk::DeviceSize bytes) {
    if (!bytes) return;
    if (offset>size_ || bytes>size_-offset) throw std::out_of_range("Device table upload outside allocation");
    Buffer staging(ctx_,bytes,vk::BufferUsageFlagBits::eTransferSrc,Access::Upload);
    staging.write(data,size_t(bytes));
    upload(ctx_,[&](vk::CommandBuffer cmd) {
        cmd.copyBuffer(staging.handle(),handle(),vk::BufferCopy(0,offset,bytes));
        const vk::MemoryBarrier2 done(vk::PipelineStageFlagBits2::eCopy,vk::AccessFlagBits2::eTransferWrite,
                                      vk::PipelineStageFlagBits2::eAllCommands,vk::AccessFlagBits2::eMemoryRead);
        cmd.pipelineBarrier2(vk::DependencyInfo{}.setMemoryBarriers(done));
    });
}

void DeviceTable::flush(vk::CommandBuffer cmd, Buffer& staging, vk::DeviceSize& at, uint64_t frame) {
    using Stage=vk::PipelineStageFlagBits2;
    using Mask=vk::AccessFlagBits2;
    if (source_) {
        // The previous frame may still write the old contents from shaders.
        const vk::MemoryBarrier2 written(Stage::eComputeShader|Stage::eCopy|Stage::eClear,Mask::eShaderStorageWrite|Mask::eTransferWrite,
                                         Stage::eCopy,Mask::eTransferRead);
        cmd.pipelineBarrier2(vk::DependencyInfo{}.setMemoryBarriers(written));
        cmd.copyBuffer(source_->handle(),buffer_->handle(),vk::BufferCopy(0,0,sourceSize_));
        retired_.push_back({frame,sourceSize_,std::move(source_)});
        ctx_.growthBytes+=sourceSize_;
        ctx_.deferredBytes+=sourceSize_;
        if (!ops_.empty()) {
            const vk::MemoryBarrier2 copied(Stage::eCopy,Mask::eTransferWrite,Stage::eCopy|Stage::eClear,Mask::eTransferWrite);
            cmd.pipelineBarrier2(vk::DependencyInfo{}.setMemoryBarriers(copied));
        }
    }
    if (!bytes_.empty()) staging.write(bytes_.data(),bytes_.size(),size_t(at));
    // Most tables have just one coalesced write. It has no intra-batch
    // hazards and needs neither an interval map nor a copy vector.
    if(ops_.size()==1){
        const auto& op=ops_.front();
        if(op.fill)cmd.fillBuffer(handle(),op.offset,op.bytes,op.value);
        else cmd.copyBuffer(staging.handle(),handle(),vk::BufferCopy(at+op.from,op.offset,op.bytes));
        ops_.clear();
    }
    std::vector<vk::BufferCopy> copies;
    const auto copy=[&] {
        if (!copies.empty()) cmd.copyBuffer(staging.handle(),handle(),copies);
        copies.clear();
    };
    // What was freed and given away again is written twice. Nothing orders the
    // regions of one copy, so a later update waits for those it writes over.
    std::map<vk::DeviceSize,vk::DeviceSize> written; // End of each range by its start, since the last barrier.
    for (const auto& op : ops_) {
        const auto after=written.lower_bound(op.offset);
        if ((after!=written.end() && after->first<op.offset+op.bytes) ||
            (after!=written.begin() && std::prev(after)->second>op.offset)) {
            copy();
            const vk::MemoryBarrier2 before(Stage::eCopy|Stage::eClear,Mask::eTransferWrite,Stage::eCopy|Stage::eClear,Mask::eTransferWrite);
            cmd.pipelineBarrier2(vk::DependencyInfo{}.setMemoryBarriers(before));
            written.clear();
        }
        written.emplace(op.offset,op.offset+op.bytes);
        if (op.fill) cmd.fillBuffer(handle(),op.offset,op.bytes,op.value);
        else copies.emplace_back(at+op.from,op.offset,op.bytes);
    }
    copy();
    at+=vk::DeviceSize(bytes_.size());
    at=(at+15)&~vk::DeviceSize(15);
    ops_.clear();
    bytes_.clear();
}

void DeviceTable::release(uint64_t frame) {
    std::erase_if(retired_,[&](const Old& o){
        if(o.frame+RetireFrames>frame)return false;
        ctx_.deferredBytes-=o.bytes;
        return true;
    });
}

vk::UniqueImageView makeView(vk::Device device, vk::Image image, vk::Format format, vk::ImageAspectFlags aspect,
                             uint32_t levels) {
    return device.createImageViewUnique({{}, image, vk::ImageViewType::e2D, format, {}, {aspect, 0, levels, 0, 1}});
}

ImageResource::ImageResource(Context& ctx, vk::Extent2D size, vk::Format format, vk::ImageUsageFlags use,
                             vk::SampleCountFlagBits samples, uint32_t levels, uint32_t volumeDepth)
    : allocator_(ctx.allocator.get()) {
    const auto aspect = use & vk::ImageUsageFlagBits::eDepthStencilAttachment ?
        vk::ImageAspectFlagBits::eDepth : vk::ImageAspectFlagBits::eColor;
    vk::ImageCreateInfo info({}, volumeDepth?vk::ImageType::e3D:vk::ImageType::e2D,
                             format, {size.width, size.height, volumeDepth?volumeDepth:1u}, levels, 1,
                             samples, vk::ImageTiling::eOptimal, use);
    VmaAllocationCreateInfo memoryInfo{};
    memoryInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    check(vmaCreateImage(allocator_, &static_cast<const VkImageCreateInfo&>(info), &memoryInfo,
                         &image_, &memory_, nullptr), "Create render attachment");
    try {
        if(volumeDepth)
            view_=ctx.device->createImageViewUnique({{},image_,vk::ImageViewType::e3D,format,{},{aspect,0,levels,0,1}});
        else view_ = makeView(*ctx.device, image_, format, aspect, levels);
    } catch (...) {
        vmaDestroyImage(allocator_, image_, memory_);
        throw;
    }
}

VkDeviceMemory ImageResource::memory() const {
    VmaAllocationInfo allocation{};
    vmaGetAllocationInfo(allocator_,memory_,&allocation);
    return allocation.deviceMemory;
}

ImageResource::~ImageResource() {
    view_.reset();
    vmaDestroyImage(allocator_, image_, memory_);
}

Atlas::Atlas(Context& ctx, const std::filesystem::path& path) {
    using Surface = std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)>;
    const auto filename = pathText(path);
    Surface png(SDL_LoadPNG(filename.c_str()), SDL_DestroySurface);
    if (!png) throw std::runtime_error(std::string("HUD atlas: ") + SDL_GetError());
    Surface pixels(SDL_ConvertSurface(png.get(), SDL_PIXELFORMAT_RGBA32), SDL_DestroySurface);
    if (!pixels) throw std::runtime_error(SDL_GetError());
    const vk::Extent2D size(static_cast<uint32_t>(pixels->w), static_cast<uint32_t>(pixels->h));
    const size_t bytes = size_t(pixels->pitch) * size.height;
    Buffer staging(ctx, bytes, vk::BufferUsageFlagBits::eTransferSrc, Access::Upload);
    staging.write(pixels->pixels, bytes);
    image = std::make_unique<ImageResource>(ctx, size, vk::Format::eR8G8B8A8Srgb,
        vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eTransferDst, vk::SampleCountFlagBits::e1);
    upload(ctx, [&](vk::CommandBuffer cmd) {
        using Stage = vk::PipelineStageFlagBits2;
        using Mask = vk::AccessFlagBits2;
        using Layout = vk::ImageLayout;
        const vk::ImageSubresourceRange range(vk::ImageAspectFlagBits::eColor,0,1,0,1);
        const vk::ImageMemoryBarrier2 before(Stage::eNone, Mask::eNone, Stage::eCopy, Mask::eTransferWrite,
            Layout::eUndefined, Layout::eTransferDstOptimal, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED,
            image->image(), range);
        cmd.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(before));
        vk::BufferImageCopy region(0, static_cast<uint32_t>(pixels->pitch/4), 0,
            {vk::ImageAspectFlagBits::eColor,0,0,1}, {}, {size.width,size.height,1});
        cmd.copyBufferToImage(staging.handle(), image->image(), Layout::eTransferDstOptimal, region);
        const vk::ImageMemoryBarrier2 after(Stage::eCopy, Mask::eTransferWrite, Stage::eFragmentShader,
            Mask::eShaderSampledRead, Layout::eTransferDstOptimal, Layout::eShaderReadOnlyOptimal,
            VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, image->image(), range);
        cmd.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(after));
    });
    vk::SamplerCreateInfo sampling;
    sampling.minFilter = sampling.magFilter = vk::Filter::eLinear;
    sampling.addressModeU = sampling.addressModeV = vk::SamplerAddressMode::eClampToEdge;
    sampler = ctx.device->createSamplerUnique(sampling);
    const auto type = vk::DescriptorType::eCombinedImageSampler;
    vk::DescriptorSetLayoutBinding binding(0, type, 1, vk::ShaderStageFlagBits::eFragment);
    layout = ctx.device->createDescriptorSetLayoutUnique(vk::DescriptorSetLayoutCreateInfo{}.setBindings(binding));
    const vk::DescriptorPoolSize poolSize(type,1);
    pool = ctx.device->createDescriptorPoolUnique(vk::DescriptorPoolCreateInfo({},1,1,&poolSize));
    set = ctx.device->allocateDescriptorSets({*pool,1,&*layout}).front();
    const vk::DescriptorImageInfo info(*sampler, image->view(), vk::ImageLayout::eShaderReadOnlyOptimal);
    const vk::WriteDescriptorSet write(set,0,0,1,type,&info);
    ctx.device->updateDescriptorSets(write, {});
}

} // namespace be::vulkan
