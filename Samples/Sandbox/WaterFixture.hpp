#pragma once
#include "Scene/StaticScene.hpp"

namespace sandbox {
// A dry and a water receiver under the same light with the same occluder.
// The static wall lies above both mirrors. Only the right half is water.
inline be::StaticScene waterFixture(){
    be::StaticScene scene;
    auto& mesh=scene.mesh;
    mesh.minimum={-5,0,-5};
    mesh.maximum={5,4,5};
    const auto quad=[&](glm::vec3 o,glm::vec3 x,glm::vec3 y,bool water,glm::vec4 color){
        const auto first=uint32_t(mesh.vertices.size());
        const auto indices=uint32_t(mesh.indices.size());
        const auto n=glm::normalize(glm::cross(x,y));
        for(auto p:{o,o+x,o+x+y,o+y})mesh.vertices.push_back({p,n,glm::vec4(1)});
        for(uint32_t i:{0u,1u,2u,0u,2u,3u})mesh.indices.push_back(first+i);
        auto& part=mesh.parts.emplace_back();
        part.firstIndex=indices;
        part.indexCount=6;
        part.material=uint32_t(mesh.materials.size());
        part.center=o+.5f*(x+y);
        part.radius=.5f*glm::length(x+y);
        auto& material=mesh.materials.emplace_back();
        material.waterSurface=water;
        material.doubleSided=true;
        material.base=color;
        material.metallic=.35f;
        material.roughness=.15f;
    };
    quad({-5,0,5},{5,0,0},{0,0,-10},false,{.2f,.3f,.4f,1});
    quad({0,0,5},{5,0,0},{0,0,-10},true,{.2f,.3f,.4f,1});
    quad({-4,0,-2},{8,0,0},{0,4,0},false,{.8f,.3f,.2f,1});
    scene.camera=be::Viewpoint{{0,1.5f,4},glm::normalize(glm::vec3(0,-.4f,-1)),1.f};
    return scene;
}
} // namespace sandbox
