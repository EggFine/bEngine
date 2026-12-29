#include "RHI/Vulkan/RayScene.hpp"
#include "Assets/TextureCook.hpp"
#include "RHI/Vulkan/Vertices.hpp"
#include <algorithm>
#include <map>
#include <stdexcept>

#include <chrono>

namespace be::vulkan {
namespace {
template<typename Fn>
Fn entry(vk::Device device, const char* name) {
    auto p = reinterpret_cast<Fn>(vkGetDeviceProcAddr(device,name));
    if (!p) throw std::runtime_error(std::string("Missing Vulkan entry point: ") + name);
    return p;
}
bool solid(const DrawRange& part, const Material& m) {
    return !part.skipShadow&&!m.waterSurface&&!m.unlit&&!m.animatedCaster&&m.alpha==AlphaMode::Opaque;
}
} // namespace

bool RayScene::holds(const Mesh& mesh) {
    return !mesh.materials.empty()&&std::ranges::any_of(mesh.parts,[&](const DrawRange& p){return solid(p,mesh.materials.at(p.material));});
}

RayScene::Acceleration::~Acceleration() {
    if (handle) destroy(device,handle,nullptr);
}

RayScene::RayScene(Context& ctx, const Mesh& mesh, vk::Buffer vertices, vk::Buffer indexBuffer) {
    using Usage = vk::BufferUsageFlagBits;
    const auto device = *ctx.device;
    const auto create = entry<PFN_vkCreateAccelerationStructureKHR>(device,"vkCreateAccelerationStructureKHR");
    const auto destroy = entry<PFN_vkDestroyAccelerationStructureKHR>(device,"vkDestroyAccelerationStructureKHR");
    const auto sizes = entry<PFN_vkGetAccelerationStructureBuildSizesKHR>(device,"vkGetAccelerationStructureBuildSizesKHR");
    const auto build = entry<PFN_vkCmdBuildAccelerationStructuresKHR>(device,"vkCmdBuildAccelerationStructuresKHR");
    const auto address = entry<PFN_vkGetAccelerationStructureDeviceAddressKHR>(device,"vkGetAccelerationStructureDeviceAddressKHR");
    const auto props = ctx.gpu.getProperties2<vk::PhysicalDeviceProperties2,
        vk::PhysicalDeviceAccelerationStructurePropertiesKHR>();
    const auto& limits = props.get<vk::PhysicalDeviceAccelerationStructurePropertiesKHR>();
    const VkDeviceSize alignment = limits.minAccelerationStructureScratchOffsetAlignment;
    const auto bda = [&](const Buffer& b) { return device.getBufferAddress(vk::BufferDeviceAddressInfo(b.handle())); };
    const auto addressOf = [&](vk::Buffer b) { return device.getBufferAddress(vk::BufferDeviceAddressInfo(b)); };
    const auto construct = [&](Acceleration& out, VkAccelerationStructureTypeKHR type,
                               const VkAccelerationStructureGeometryKHR& input, uint32_t count) {
        const auto start=std::chrono::steady_clock::now();
        VkAccelerationStructureBuildGeometryInfoKHR job{};
        job.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
        job.type = type;
        job.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
        job.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
        job.geometryCount = 1;
        job.pGeometries = &input;
        VkAccelerationStructureBuildSizesInfoKHR size{};
        size.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
        sizes(device,VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,&job,&count,&size);
        out.device = device;
        out.destroy = destroy;
        out.storage = std::make_unique<Buffer>(ctx,size.accelerationStructureSize,
            Usage::eAccelerationStructureStorageKHR | Usage::eShaderDeviceAddress,Access::Device);
        VkAccelerationStructureCreateInfoKHR info{};
        info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
        info.type = type;
        info.size = size.accelerationStructureSize;
        info.buffer = out.storage->handle();
        check(create(device,&info,nullptr,&out.handle),"Create acceleration structure");
        Buffer scratch(ctx,size.buildScratchSize+alignment,Usage::eStorageBuffer|Usage::eShaderDeviceAddress,Access::Device);
        job.scratchData.deviceAddress = (bda(scratch)+alignment-1) & ~(alignment-1);
        job.dstAccelerationStructure = out.handle;
        VkAccelerationStructureBuildRangeInfoKHR range{};
        range.primitiveCount = count;
        const auto* ranges = &range;
        upload(ctx,[&](vk::CommandBuffer cmd) {
            build(cmd,1,&job,&ranges);
            using S = vk::PipelineStageFlagBits2;
            using A = vk::AccessFlagBits2;
            const vk::MemoryBarrier2 ready(S::eAccelerationStructureBuildKHR,A::eAccelerationStructureWriteKHR,
                S::eAccelerationStructureBuildKHR | S::eFragmentShader,A::eAccelerationStructureReadKHR);
            cmd.pipelineBarrier2(vk::DependencyInfo{}.setMemoryBarriers(ready));
        });
        auto& ms=type==VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR?ctx.blasMs:ctx.tlasMs;
        ms+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
    };

    // Flattened scenes keep one static BLAS. Placed ranges reuse the same
    // vertex and index streams for raster, sun and ray queries.
    const auto usage = Usage::eShaderDeviceAddress | Usage::eAccelerationStructureBuildInputReadOnlyKHR;
    auto makeBottom=[&](Acceleration& dest,VkDeviceAddress indexAddress,uint32_t triangles){
        if (!triangles || triangles>limits.maxPrimitiveCount)
            throw std::runtime_error("No suitable opaque triangle set for a BLAS");
        VkAccelerationStructureGeometryKHR shape{};
        shape.sType=VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
        shape.geometryType=VK_GEOMETRY_TYPE_TRIANGLES_KHR;
        shape.flags=VK_GEOMETRY_OPAQUE_BIT_KHR;
        auto& tr=shape.geometry.triangles;
        tr.sType=VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
        tr.vertexFormat=VK_FORMAT_R32G32B32_SFLOAT;
        tr.vertexData.deviceAddress=addressOf(vertices)+offsetof(PackedVertex,position);
        tr.vertexStride=sizeof(PackedVertex);
        tr.maxVertex=uint32_t(mesh.vertices.size()-1);
        tr.indexType=VK_INDEX_TYPE_UINT32;
        tr.indexData.deviceAddress=indexAddress;
        construct(dest,VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,shape,triangles);
        VkAccelerationStructureDeviceAddressInfoKHR query{};
        query.sType=VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
        query.accelerationStructure=dest.handle;
        return address(device,&query);
    };
    std::vector<VkAccelerationStructureInstanceKHR> refs;
    auto instance=[&](VkDeviceAddress ref,glm::vec2 xz,glm::vec3 p,uint32_t tint){
        VkAccelerationStructureInstanceKHR inst{};
        auto& m=inst.transform.matrix;
        m[0][0]=xz.x;m[0][2]=xz.y;m[1][1]=glm::length(xz);m[2][0]=-xz.y;m[2][2]=xz.x;
        m[0][3]=p.x;m[1][3]=p.y;m[2][3]=p.z;
        inst.mask=0xff;inst.flags=VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
        inst.instanceCustomIndex=tint&0x00ffffff;
        inst.accelerationStructureReference=ref;
        refs.push_back(inst);
    };
    std::vector<uint32_t> indices;
    // Off-screen ray hits can lie outside the mirrored color buffer. Store a
    // representative diffuse reflectance once per material, reused by instances.
    std::vector<uint32_t> colors(mesh.materials.size());
    for(size_t i=0;i<colors.size();++i){
        const auto& m=mesh.materials[i];
        auto c=glm::vec3(m.base);
        if(m.textures[0]>=0){
            const auto& t=mesh.textures.at(m.textures[0]);
            glm::vec3 avg{};
            for(uint32_t j=0;j<256;++j){
                const size_t x=(2*(j%16)+1)*t.width/32,y=(2*(j/16)+1)*t.height/32;
                const auto a=texel(t,uint32_t(x),uint32_t(y));
                auto v=glm::vec3(a[0],a[1],a[2])/255.f;
                avg+=t.srgb?v*v:v;
            }
            c*=avg/256.f;
        }
        const auto q=glm::uvec3(glm::sqrt(glm::clamp(c,0.f,1.f))*254.f+1.f);
        colors[i]=q.x|(q.y<<8)|(q.z<<16);
    }
    std::map<std::pair<uint32_t,uint32_t>,VkDeviceAddress> shared;
    const auto indexBase=addressOf(indexBuffer);
    for(const auto& range:mesh.parts){
        const auto& m=mesh.materials.at(range.material);
        if(!solid(range,m))continue;
        // Match placedPosition() in Material.slang. A draw distance only
        // enables culling. Ordinary bounded geometry can have zero placement.
        if(range.originHeight.w<0){
            auto [it,created]=shared.try_emplace(std::make_pair(range.firstIndex,range.indexCount),0);
            if(created){
                auto& blas=*prototypes_.emplace_back(std::make_unique<Acceleration>());
                it->second=makeBottom(blas,indexBase+range.firstIndex*sizeof(uint32_t),range.indexCount/3);
            }
            instance(it->second,range.placement,glm::vec3(range.originHeight),colors[range.material]);
        }else{
            const auto it=mesh.indices.begin()+range.firstIndex;
            indices.insert(indices.end(),it,it+range.indexCount);
        }
    }
    if(!indices.empty()){
        Buffer ib(ctx,indices.size()*sizeof(uint32_t),usage,Access::Upload);
        ib.write(indices.data(),indices.size()*sizeof(uint32_t));
        instance(makeBottom(bottom_,bda(ib),uint32_t(indices.size()/3)),{1,0},{0,0,0},0);
    }
    if(refs.empty()||refs.size()>limits.maxInstanceCount)throw std::runtime_error("Invalid ray instance count");
    Buffer instances(ctx,refs.size()*sizeof(refs[0]),usage,Access::Upload);
    instances.write(refs.data(),refs.size()*sizeof(refs[0]));
    VkAccelerationStructureGeometryKHR top{};
    top.sType=VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
    top.geometryType=VK_GEOMETRY_TYPE_INSTANCES_KHR;
    top.geometry.instances.sType=VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
    top.geometry.instances.data.deviceAddress=bda(instances);
    construct(top_,VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR,top,uint32_t(refs.size()));
    ctx.log.info("Ray queries active | {} opaque BLAS | TLAS: {} instances",shared.size()+!indices.empty(),refs.size());
}
} // namespace be::vulkan
