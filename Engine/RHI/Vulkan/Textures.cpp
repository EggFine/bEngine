#include "RHI/Vulkan/Textures.hpp"
#include "Assets/TextureCook.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <stdexcept>

namespace be::vulkan {
namespace {
using Stage = vk::PipelineStageFlagBits2;
using Mask = vk::AccessFlagBits2;
using Layout = vk::ImageLayout;
using F = vk::FormatFeatureFlagBits;

TextureUpload prepare(Context& ctx, uint32_t slot, uint64_t serial, Texture source) {
    TextureUpload u;
    u.slot=slot;
    u.serial=serial;
    try {
        Texture t=sampleable(ctx,source)?std::move(source):decoded(source);
        u.width=t.width;
        u.height=t.height;
        u.blocks=t.format!=TextureFormat::RGBA8;
        checkTexture(t);
        vk::Format format;
        if (u.blocks) {
            for (const auto& level : t.levels) u.levelBytes.push_back(level.size());
            format=blockFormat(t);
        } else {
            u.levelBytes.push_back(t.rgba.size());
            format=t.srgb?vk::Format::eR8G8B8A8Srgb:vk::Format::eR8G8B8A8Unorm;
        }
        u.levels=imageLevels(ctx,t);
        for (const auto b : u.levelBytes) u.bytes+=b;
        using Usage=vk::ImageUsageFlagBits;
        u.image=std::make_unique<ImageResource>(ctx,vk::Extent2D(t.width,t.height),format,
            Usage::eSampled|Usage::eTransferSrc|Usage::eTransferDst,vk::SampleCountFlagBits::e1,u.levels);
        u.sampler=makeSampler(ctx,t,u.levels);
        u.staging=std::make_unique<Buffer>(ctx,u.bytes,vk::BufferUsageFlagBits::eTransferSrc,Access::Upload);
        if (u.blocks) {
            vk::DeviceSize at=0;
            for (const auto& level : t.levels) { u.staging->write(level.data(),level.size(),size_t(at)); at+=level.size(); }
        } else u.staging->write(t.rgba.data(),t.rgba.size());
    } catch (const std::exception& e) {
        u.error=e.what();
        u.image.reset();
        u.staging.reset();
    }
    return u;
}
} // namespace

void checkTexture(const Texture& t) {
    if (t.released()) throw std::logic_error("Texture "+t.name+" was released: restore it before uploading it");
    if (t.format==TextureFormat::RGBA8) {
        if (!t.width || !t.height || size_t(t.width)*t.height*4!=t.rgba.size()) throw std::invalid_argument("Invalid RGBA texture");
        return;
    }
    const auto count=uint32_t(t.levels.size());
    if (!t.width || !t.height || count!=uint32_t(std::bit_width(std::max(t.width,t.height))))
        throw std::invalid_argument("Invalid cooked texture");
    for (uint32_t l=0;l<count;++l) {
        const size_t w=std::max(1u,t.width>>l), h=std::max(1u,t.height>>l);
        if (t.levels[l].size()!=(w+3)/4*((h+3)/4)*16) throw std::invalid_argument("Invalid cooked texture level");
    }
}

vk::SamplerAddressMode address(Wrap w) {
    if (w == Wrap::Mirror) return vk::SamplerAddressMode::eMirroredRepeat;
    if (w == Wrap::Clamp) return vk::SamplerAddressMode::eClampToEdge;
    return vk::SamplerAddressMode::eRepeat;
}

vk::Format blockFormat(const Texture& t) {
    if (t.format==TextureFormat::BC5) return vk::Format::eBc5UnormBlock;
    return t.srgb ? vk::Format::eBc7SrgbBlock : vk::Format::eBc7UnormBlock;
}

void generateMips(vk::CommandBuffer cmd,vk::Image image,uint32_t width,uint32_t height,
                  uint32_t levels,Layout from,Stage writer,Mask access) {
    constexpr auto color = vk::ImageAspectFlagBits::eColor;
    const auto barrier = [&](uint32_t level, uint32_t count, Layout from, Layout to,
                             Stage src, Mask read, Stage dst, Mask write) {
        vk::ImageMemoryBarrier2 b(src,read,dst,write,from,to,VK_QUEUE_FAMILY_IGNORED,
            VK_QUEUE_FAMILY_IGNORED,image,{color,level,count,0,1});
        cmd.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(b));
    };
    // Only the base level was uploaded or rendered. Subsequent levels may
    // still be sampled by the preceding frame when the atlas is shared.
    if(levels>1)barrier(1,levels-1,Layout::eUndefined,Layout::eTransferDstOptimal,
        Stage::eAllCommands,Mask::eMemoryRead,Stage::eBlit,Mask::eTransferWrite);
    int32_t w = int32_t(width), h = int32_t(height);
    for (uint32_t i=1;i<levels;++i) {
        barrier(i-1,1,from,Layout::eTransferSrcOptimal,writer,access,Stage::eBlit,Mask::eTransferRead);
        vk::ImageBlit region;
        region.srcSubresource = vk::ImageSubresourceLayers(color,i-1,0,1);
        region.dstSubresource = vk::ImageSubresourceLayers(color,i,0,1);
        region.srcOffsets[1] = vk::Offset3D(w,h,1);
        w = std::max(w/2,1);
        h = std::max(h/2,1);
        region.dstOffsets[1] = vk::Offset3D(w,h,1);
        cmd.blitImage(image,Layout::eTransferSrcOptimal,image,Layout::eTransferDstOptimal,region,vk::Filter::eLinear);
        from=Layout::eTransferDstOptimal;writer=Stage::eBlit;access=Mask::eTransferWrite;
    }
    if (levels>1) {
        barrier(0,levels-1,Layout::eTransferSrcOptimal,Layout::eShaderReadOnlyOptimal,
            Stage::eAllTransfer,Mask::eTransferRead,Stage::eFragmentShader,Mask::eShaderSampledRead);
    }
    barrier(levels-1,1,from,Layout::eShaderReadOnlyOptimal,writer,access,Stage::eFragmentShader,Mask::eShaderSampledRead);
}

bool sampleable(const Context& ctx, const Texture& t) {
    if (t.format==TextureFormat::RGBA8) return true;
    const auto needs = F::eSampledImage | F::eSampledImageFilterLinear | F::eTransferDst;
    return (ctx.gpu.getFormatProperties(blockFormat(t)).optimalTilingFeatures & needs) == needs;
}

Texture decoded(const Texture& t) {
    Texture copy;
    copy.width=t.width;
    copy.height=t.height;
    copy.srgb=t.srgb;
    copy.u=t.u;
    copy.v=t.v;
    copy.nearest=t.nearest;
    copy.name=t.name;
    copy.cooked=t.cooked;
    copy.rgba=texturePixels(t,0);
    if (t.format==TextureFormat::BC5)
        for (size_t i=0;i<copy.rgba.size();i+=4) {
            const float x=copy.rgba[i]/127.5f-1, y=copy.rgba[i+1]/127.5f-1;
            copy.rgba[i+2]=uint8_t(std::lround((std::sqrt(std::max(0.f,1-x*x-y*y))+1)*127.5f));
        }
    return copy;
}

uint32_t imageLevels(const Context& ctx, const Texture& t) {
    if (t.format!=TextureFormat::RGBA8) return uint32_t(t.levels.size());
    const auto format=t.srgb?vk::Format::eR8G8B8A8Srgb:vk::Format::eR8G8B8A8Unorm;
    const auto needs = F::eBlitSrc | F::eBlitDst | F::eSampledImageFilterLinear;
    return (ctx.gpu.getFormatProperties(format).optimalTilingFeatures & needs) == needs ?
        uint32_t(std::bit_width(std::max(t.width,t.height))) : 1u;
}

vk::UniqueSampler makeSampler(const Context& ctx, const Texture& t, uint32_t levels) {
    vk::SamplerCreateInfo s;
    s.addressModeU = address(t.u);
    s.addressModeV = address(t.v);
    s.magFilter = s.minFilter = t.nearest ? vk::Filter::eNearest : vk::Filter::eLinear;
    s.mipmapMode = t.nearest ? vk::SamplerMipmapMode::eNearest : vk::SamplerMipmapMode::eLinear;
    s.maxLod = float(levels-1);
    s.anisotropyEnable = !t.nearest && ctx.anisotropy > 1 && levels > 1;
    s.maxAnisotropy = ctx.anisotropy;
    return ctx.device->createSamplerUnique(s);
}

vk::DeviceSize recordPiece(vk::CommandBuffer cmd, TextureUpload& u, vk::DeviceSize budget) {
    constexpr auto color=vk::ImageAspectFlagBits::eColor;
    const auto image=u.image->image();
    const auto copied=u.blocks?u.levels:1u; // Plain textures get level 0; blits make the rest.
    if (!u.started) {
        // Rows copied in later frames write other texels, so one transition serves them all.
        const vk::ImageMemoryBarrier2 b(Stage::eNone,Mask::eNone,Stage::eCopy,Mask::eTransferWrite,
            Layout::eUndefined,Layout::eTransferDstOptimal,VK_QUEUE_FAMILY_IGNORED,VK_QUEUE_FAMILY_IGNORED,image,{color,0,copied,0,1});
        cmd.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(b));
        u.started=true;
    }
    std::vector<vk::BufferImageCopy> regions;
    vk::DeviceSize sent=0;
    while (!u.copied() && (sent==0 || sent<budget)) {
        const uint32_t w=std::max(1u,u.width>>u.level), h=std::max(1u,u.height>>u.level);
        const uint32_t unit=u.blocks?4u:1u;          // Texel rows per row of data.
        const uint32_t rows=(h+unit-1)/unit;
        const auto rowBytes=u.levelBytes[u.level]/rows;
        const auto room=sent<budget?(budget-sent)/rowBytes:0;
        const auto take=uint32_t(std::clamp<vk::DeviceSize>(room,1,rows-u.row));
        const uint32_t top=u.row*unit;
        regions.emplace_back(u.offset,0,0,vk::ImageSubresourceLayers(color,u.level,0,1),vk::Offset3D(0,int32_t(top),0),
                             vk::Extent3D(w,std::min(h-top,take*unit),1));
        u.offset+=take*rowBytes;
        sent+=take*rowBytes;
        u.row+=take;
        if (u.row==rows) { ++u.level; u.row=0; }
    }
    cmd.copyBufferToImage(u.staging->handle(),image,Layout::eTransferDstOptimal,regions);
    if (!u.copied()) return sent;
    if (!u.blocks) {
        generateMips(cmd,image,u.width,u.height,u.levels,Layout::eTransferDstOptimal,Stage::eCopy,Mask::eTransferWrite);
        return sent;
    }
    const vk::ImageMemoryBarrier2 b(Stage::eCopy,Mask::eTransferWrite,Stage::eVertexShader|Stage::eFragmentShader,Mask::eShaderSampledRead,
        Layout::eTransferDstOptimal,Layout::eShaderReadOnlyOptimal,VK_QUEUE_FAMILY_IGNORED,VK_QUEUE_FAMILY_IGNORED,image,{color,0,u.levels,0,1});
    cmd.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(b));
    return sent;
}

TextureStreamer::TextureStreamer(Context& ctx, vk::DeviceSize ahead) : ctx_(ctx), ahead_(ahead), worker_([this]{ run(); }) {}

TextureStreamer::~TextureStreamer() {
    {
        std::lock_guard lock(mutex_);
        stop_=true;
        jobs_.clear();
    }
    wake_.notify_all();
    worker_.join();
}

void TextureStreamer::dispose(Trash trash) {
    {
        std::lock_guard lock(mutex_);
        trash_.push_back(std::move(trash));
    }
    wake_.notify_one();
}

void TextureStreamer::submit(uint32_t slot, uint64_t serial, Texture texture) {
    {
        std::lock_guard lock(mutex_);
        jobs_.push_back({slot,serial,std::move(texture)});
    }
    wake_.notify_one();
}

std::optional<TextureUpload> TextureStreamer::next(vk::DeviceSize budget) {
    std::optional<TextureUpload> out;
    {
        std::lock_guard lock(mutex_);
        ahead_=std::max(ahead_,2*budget); // Two frames' worth at least.
        if (done_.empty()) return out;
        out=std::move(done_.front());
        done_.pop_front();
        doneBytes_-=out->bytes;
    }
    wake_.notify_one();
    return out;
}

size_t TextureStreamer::pending() const {
    std::lock_guard lock(mutex_);
    return jobs_.size()+working_+done_.size();
}

void TextureStreamer::run() {
    for (;;) {
        Job job;
        std::vector<Trash> trash;
        {
            std::unique_lock lock(mutex_);
            wake_.wait(lock,[&]{ return stop_ || !trash_.empty() || (!jobs_.empty() && doneBytes_<ahead_); });
            if (stop_) return;
            trash.swap(trash_);
            if (jobs_.empty() || doneBytes_>=ahead_) continue; // Frees the trash outside the lock.
            job=std::move(jobs_.front());
            jobs_.pop_front();
            ++working_;
        }
        trash.clear();
        auto ready=prepare(ctx_,job.slot,job.serial,std::move(job.texture));
        std::lock_guard lock(mutex_);
        --working_;
        if (stop_) return;
        doneBytes_+=ready.bytes;
        done_.push_back(std::move(ready));
    }
}

} // namespace be::vulkan
