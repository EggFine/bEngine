#include "Runtime/PrefabView.hpp"
#include "Renderer/Renderer.hpp"
#include <algorithm>

namespace be::play {
struct PrefabView::Batch {
    Renderer& renderer;
    std::vector<uint32_t> materials;
    std::unique_ptr<ResidentPage> page;
    std::vector<PointLight> lights;
    std::shared_ptr<const Prefab> source;
    glm::vec3 origin{};
    explicit Batch(Renderer& r):renderer(r){}
    ~Batch() {
        page.reset();
        for(auto index:materials) renderer.removeMaterial(index);
    }
    void build() {
        WorldPage mesh;
        materials.reserve(source->materials.size());
        for(auto& s:source->materials) {
            Material m;
            m.name=s.name;m.base={s.color,1};m.roughness=s.roughness;m.metallic=s.metallic;
            m.emissive=s.emission*s.color;
            materials.push_back(renderer.addMaterial(m));
        }
        std::vector<glm::mat4> matrices;
        for(auto& p:source->parts) {
            auto transform=(p.parent<0?glm::mat4(1):matrices.at(p.parent))*p.transform.matrix();
            matrices.push_back(transform);
            auto center=glm::vec3(transform[3]);
            if(p.intensity>0) lights.push_back({{center,p.radius},{source->materials[p.material].color,p.intensity}});
            if(!p.visible)continue;
            DrawRange range{uint32_t(mesh.indices.size()),36,false,materials[p.material]};
            range.center=center;
            range.drawDistance=150;
            range.originHeight.w=-1;
            range.placement={1,0};
            const auto normal=glm::transpose(glm::inverse(glm::mat3(transform)));
            for(int i=0;i<3;++i) for(int sign:{-1,1}) {
                glm::vec3 u{},v{},n{};
                n[i]=float(sign);u[(i+1)%3]=1;v[(i+2)%3]=float(sign);
                auto first=uint32_t(mesh.vertices.size());
                for(int b:{-1,1}) for(int a:{-1,1}) {
                    glm::vec3 pos=transform*glm::vec4((n+u*float(a)+v*float(b))*.5f,1);
                    range.radius=std::max(range.radius,glm::length(pos-center));
                    mesh.vertices.push_back({pos,glm::normalize(normal*n),glm::vec4(1)});
                }
                for(auto j:{0,1,2,1,3,2}) mesh.indices.push_back(first+j);
            }
            mesh.parts.push_back(range);
        }
        if(!mesh.parts.empty()) page=WorldRenderer(renderer).upload(mesh);
    }
    void place(glm::vec3 p) {
        if(page) page->place(p);
        origin=p;
    }
};
PrefabView::PrefabView(Renderer& renderer):renderer_(renderer){}
PrefabView::~PrefabView()=default;
bool PrefabView::refresh(const AssetHandle<Prefab>& asset,glm::vec3 origin) {
    auto model=asset.snapshot();
    if(!model)return false;
    if(batch_ && model==batch_->source) {
        if(batch_->origin!=origin) batch_->place(origin);
        return false;
    }
    auto next=std::make_unique<Batch>(renderer_);
    next->source=std::move(model);
    next->build();
    next->place(origin);
    batch_=std::move(next);
    return true;
}
void PrefabView::lights(std::vector<PointLight>& lights) const {
    if(!batch_)return;
    for(auto light:batch_->lights) {
        light.positionRadius+=glm::vec4(batch_->origin,0);
        lights.push_back(light);
    }
}
} // namespace be::play
