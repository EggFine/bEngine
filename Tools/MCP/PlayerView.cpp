#include "PlayerView.hpp"
#include "Preview.hpp"
#include "Palette.hpp"
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>

namespace be::mcp {
struct PlayerView::Page final : ResidentPage {
    PlayerView& display;
    WorldPage data;
    glm::vec3 offset{};
    Page(PlayerView& owner,const WorldPage& page):display(owner),data(page) {
        display.pages_.push_back(this);
    }
    void place(glm::vec3 at) override { offset=at; }
    ~Page() override { std::erase(display.pages_,this); }
};

WorldOptions PlayerView::configure(WorldOptions options) {
    options.renderPages=true;
    colors_=town::palette(options.materials);
    return options;
}

std::unique_ptr<ResidentPage> PlayerView::upload(const WorldPage& page) {
    return std::make_unique<Page>(*this,page);
}

std::string PlayerView::capture(WorldRuntime& world,const play::PlayerControl& player) {
    constexpr Extent size{640,480};
    auto eye=world.local(player.eye()),forward=player.forward();
    auto right=glm::normalize(glm::cross(forward,glm::vec3(0,1,0))),up=glm::cross(right,forward);
    Mesh mesh;
    for (auto page:pages_) {
        const auto& data=page->data;
        for (auto& part:data.parts) {
            auto d=part.center+page->offset-eye;
            float z=glm::dot(d,forward),r=part.radius;
            if (z<-r || z>48+r || std::abs(glm::dot(d,right))>.74f*z+1.26f*r ||
                std::abs(glm::dot(d,up))>.55f*z+1.15f*r) continue;
            const auto& material=colors_.materials.at(part.material);
            if (material.alpha==AlphaMode::Blend) continue;
            auto at=page->offset+glm::vec3(part.originHeight);
            for (unsigned j=0;j<part.indexCount;++j) {
                auto v=data.vertices.at(data.indices.at(part.firstIndex+j));
                v.position=at+building::kit::rotate(part.placement,v.position);
                v.normal=building::kit::rotate(part.placement,v.normal);
                v.color*=material.base;
                mesh.indices.push_back(uint32_t(mesh.vertices.size()));
                mesh.vertices.push_back(v);
            }
        }
    }
    Model3D model{&mesh};
    Layer3D view;
    view.models={&model,1};
    view.eye=eye;
    view.ambient={.54f,.56f,.59f};
    view.gloss=.035f;
    view.viewProjection=glm::perspectiveRH_ZO(player.fov,player.aspect,.05f,48.f)*
                        glm::lookAtRH(eye,eye+forward,up);
    auto rgba=buffer_.render(size,view);
    std::vector<uint32_t> pixels(size.width*size.height);
    for (int y=0;y<size.height;++y) for (int x=0;x<size.width;++x) {
        const auto i=y*size.width+x;
        auto p=rgba.data()+4*i;
        pixels[i]=p[3] ? 0xff000000u|(uint32_t(p[0])<<16)|(uint32_t(p[1])<<8)|p[2] : 0xff9dc8e8u;
        int dx=std::abs(x-size.width/2),dy=std::abs(y-size.height/2);
        if (std::min(dx,dy)<=1 && std::max(dx,dy)>=4 && std::max(dx,dy)<=10)
            pixels[i]=std::min(dx,dy)==0?0xffffffffu:0xff172333u;
    }
    return encodePng(pixels,size.width,size.height);
}
} // namespace be::mcp
