#include "Scene/Merge.hpp"

#include <meshoptimizer.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <tuple>
#include <unordered_map>

namespace be {
namespace {
// As the placed-geometry transform: scale*(cos, sin) of the yaw in placement.
glm::vec3 turn(const DrawRange& p, glm::vec3 v) {
    if (p.originHeight.w>=0) return v;
    const auto cs=p.placement;
    return {v.x*cs.x+v.z*cs.y,v.y*glm::length(cs),v.z*cs.x-v.x*cs.y};
}
glm::vec3 place(const DrawRange& p, glm::vec3 v) {
    return p.originHeight.w<0 ? turn(p,v)+glm::vec3(p.originHeight) : v;
}
glm::vec3 direction(const DrawRange& p, glm::vec3 v) {
    if (p.originHeight.w>=0) return v;
    const float scale=std::max(glm::length(p.placement),1e-6f);
    return turn(p,v)/scale;
}
// Simplifies the triangles from `first` on, over the vertices from
// `firstVertex` on, within `error` metres, and keeps only the vertices left.
void simplify(MergedGeometry& out, size_t first, size_t firstVertex, float error) {
    const size_t count=out.indices.size()-first, vertexCount=out.vertices.size()-firstVertex;
    if (count<3*64) return;
    std::vector<uint32_t> local(count), kept(count);
    for (size_t k=0;k<count;++k) local[k]=out.indices[first+k]-uint32_t(firstVertex);
    const float* positions=&out.vertices[firstVertex].position.x;
    float reached=0;
    size_t n=meshopt_simplify(kept.data(),local.data(),count,positions,vertexCount,sizeof(Vertex),3,error,
                              meshopt_SimplifyErrorAbsolute|meshopt_SimplifyPrune,&reached);
    // Many small separate pieces keep their borders: weld them regardless of topology.
    if (n>count/4) n=meshopt_simplifySloppy(kept.data(),local.data(),count,positions,vertexCount,sizeof(Vertex),
                                           nullptr,3,error,&reached);
    if (n<3 || n>=count) return;
    kept.resize(n);
    std::vector<Vertex> compact(vertexCount);
    const size_t used=meshopt_optimizeVertexFetch(compact.data(),kept.data(),n,&out.vertices[firstVertex],vertexCount,sizeof(Vertex));
    out.vertices.resize(firstVertex);
    out.vertices.insert(out.vertices.end(),compact.begin(),compact.begin()+std::ptrdiff_t(used));
    out.indices.resize(first);
    for (const auto i : kept) out.indices.push_back(i+uint32_t(firstVertex));
}
} // namespace

MergedGeometry mergePlaced(const Mesh& source, std::span<const DrawRange> parts, uint32_t level, float drawDistance, float error) {
    MergedGeometry out;
    // Parts that may share one draw keep their material, variant and shadow state.
    using Key=std::tuple<uint32_t,uint32_t,bool,bool>;
    std::map<Key,std::vector<const DrawRange*>> groups;
    glm::vec3 lo(std::numeric_limits<float>::max()), hi(-std::numeric_limits<float>::max());
    for (const auto& p : parts) {
        if (p.drawDistance<=0) continue;
        groups[{p.material,p.variant,p.skipShadow,p.solidOnly}].push_back(&p);
        lo=glm::min(lo,p.center-p.radius);
        hi=glm::max(hi,p.center+p.radius);
    }
    if (groups.empty()) return out;
    const glm::vec3 centre=(lo+hi)*.5f;
    std::unordered_map<uint32_t,uint32_t> seen;
    for (const auto& [key,members] : groups) {
        DrawRange merged{};
        merged.firstIndex=uint32_t(out.indices.size());
        merged.material=std::get<0>(key);
        merged.variant=std::get<1>(key);
        merged.skipShadow=std::get<2>(key);
        merged.solidOnly=std::get<3>(key);
        glm::vec3 low(std::numeric_limits<float>::max()), high(-low);
        const auto firstVertex=out.vertices.size();
        for (const auto* p : members) {
            // The coarsest level asked for that the part has.
            uint32_t use=0;
            for (uint32_t k=std::min<uint32_t>(level,3);k>0;--k)
                if (p->lods[k-1].indexCount) { use=k; break; }
            const auto& stream=use?source.lodIndices:source.indices;
            const uint32_t first=use?p->lods[use-1].firstIndex:p->firstIndex;
            const uint32_t count=use?p->lods[use-1].indexCount:p->indexCount;
            seen.clear();
            for (uint32_t k=0;k<count;++k) {
                const uint32_t from=stream.at(first+k);
                auto [it,fresh]=seen.try_emplace(from,uint32_t(out.vertices.size()));
                if (fresh) {
                    auto v=source.vertices.at(from);
                    v.position=place(*p,v.position)-centre;
                    v.normal=direction(*p,v.normal);
                    v.tangent=glm::vec4(direction(*p,glm::vec3(v.tangent)),v.tangent.w);
                    low=glm::min(low,v.position);
                    high=glm::max(high,v.position);
                    out.vertices.push_back(v);
                }
                out.indices.push_back(it->second);
            }
        }
        if (error>0) {
            simplify(out,merged.firstIndex,firstVertex,error);
            low=glm::vec3(std::numeric_limits<float>::max());
            high=-low;
            for (size_t v=firstVertex;v<out.vertices.size();++v) {
                low=glm::min(low,out.vertices[v].position);
                high=glm::max(high,out.vertices[v].position);
            }
        }
        merged.indexCount=uint32_t(out.indices.size())-merged.firstIndex;
        if (!merged.indexCount) continue;
        const glm::vec3 middle=(low+high)*.5f;
        float r=0;
        for (size_t v=firstVertex;v<out.vertices.size();++v) r=std::max(r,glm::length(out.vertices[v].position-middle));
        merged.center=centre+middle;
        merged.radius=r;
        // A pivot at the centre with no turn and unit scale draws the vertices as stored.
        merged.originHeight=glm::vec4(centre,-std::max(.001f,high.y-low.y));
        merged.placement={1,0};
        merged.drawDistance=drawDistance;
        out.parts.push_back(merged);
    }
    return out;
}

} // namespace be
