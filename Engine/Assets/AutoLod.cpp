#include "Assets/AutoLod.hpp"
#include <meshoptimizer.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace be {

LodChain simplifyLods(std::span<const Vertex> vertices, std::span<const uint32_t> indices,
                      std::span<const uint8_t> anchors) {
    LodChain chain{};
    if (indices.size() < 3*MinLodTriangles || vertices.empty()) return chain;
    if (indices.size()%3 != 0 ||
        std::any_of(indices.begin(),indices.end(),[&](uint32_t v){return v>=vertices.size();}))
        throw std::invalid_argument("Invalid LOD input");

    // UV islands and geometric borders remain separate. Never move source
    // vertices or drop disconnected components to meet a requested ratio.
    constexpr float weights[] = {.32f,.32f,.32f,.16f,.16f,.12f,.12f,.08f,.08f,.08f};
    using Attributes = std::array<float,std::size(weights)>;
    std::vector<Attributes> attrs;
    attrs.reserve(vertices.size());
    for (const auto& v : vertices) {
        attrs.push_back({v.normal.x,v.normal.y,v.normal.z,v.uv.x,v.uv.y,v.uv1.x,v.uv1.y,
                         v.color.x,v.color.y,v.color.z});
        for (const float f:attrs.back()) if (!std::isfinite(f)) return {};
        if (!std::isfinite(glm::dot(v.position,v.position))) return {};
    }
    const auto* positions=&vertices[0].position.x;
    const float scale=meshopt_simplifyScale(positions,vertices.size(),sizeof(Vertex));
    if (!(scale>0) || !std::isfinite(scale)) return chain;
    if (!anchors.empty() && anchors.size()!=vertices.size())
        throw std::invalid_argument("Mismatched LOD anchor count");
    // Only meshes explicitly carrying a corner mask may simplify their open
    // edges. Standard models always lock the complete geometric border.
    const unsigned flags=(anchors.empty()?unsigned(meshopt_SimplifyLockBorder):0u) |
                         meshopt_SimplifyRegularizeLight | meshopt_SimplifyErrorClamped |
                         meshopt_SimplifyPreserveFolds;
    constexpr float ratios[]={.50f,.23f,.10f};
    constexpr float errors[]={.007f,.019f,.045f};
    size_t previous=indices.size(),out=0;
    std::vector<uint32_t> temp(indices.size());
    for (size_t i=0;i<std::size(ratios);++i) {
        size_t target=3*std::max<size_t>(12,size_t(double(indices.size()/3)*ratios[i]));
        float error{};
        const size_t count=meshopt_simplifyWithAttributes(temp.data(),indices.data(),indices.size(),
            positions,vertices.size(),sizeof(Vertex),attrs.front().data(),sizeof(Attributes),
            weights,std::size(weights),anchors.empty()?nullptr:anchors.data(),target,errors[i],flags,&error);
        if (count<3 || count>previous*9/10 || !std::isfinite(error)) continue;
        auto& level=chain.levels[out++];
        level.indices.resize(count);
        meshopt_optimizeVertexCache(level.indices.data(),temp.data(),count,vertices.size());
        level.error=error*scale;
        previous=count;
    }
    return chain;
}

void appendLods(Mesh& mesh, DrawRange& part, const LodChain& chain, uint32_t firstVertex,
                const glm::mat3& basis) {
    // Bound the transform's maximum stretch using the Gram matrix. Exact for
    // a rotation with non-uniform scale and conservative for sheared parents.
    const auto gram=glm::transpose(basis)*basis;
    float maxStretch2=0;
    for (int i=0;i<3;++i)
        maxStretch2=std::max(maxStretch2,glm::dot(glm::abs(gram[i]),glm::vec3(1)));
    const float stretch=std::sqrt(maxStretch2);
    const bool mirrored=glm::determinant(basis)<0;
    float error=0;
    for (size_t i=0;i<chain.levels.size();++i) {
        const auto& level=chain.levels[i];
        if (level.indices.empty()) break;
        const size_t start=mesh.lodIndices.size();
        if (mesh.indices.size()+start+level.indices.size()>std::numeric_limits<uint32_t>::max())
            throw std::length_error("LOD index buffer exceeds uint32");
        error=std::max(error,level.error*stretch);
        part.lods[i]={uint32_t(start),uint32_t(level.indices.size()),error};
        for (uint32_t index:level.indices) mesh.lodIndices.push_back(firstVertex+index);
        if (mirrored)
            for (size_t t=start;t<mesh.lodIndices.size();t+=3)
                std::swap(mesh.lodIndices[t],mesh.lodIndices[t+1]);
    }
}

} // namespace be
