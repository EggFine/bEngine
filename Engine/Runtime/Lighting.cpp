#include "Runtime/Lighting.hpp"
#include <algorithm>
#include <cmath>

namespace be::world {
namespace {
void illuminate(RoomLight::Room& r,float floor,float height) {
    auto size=r.high-r.low;
    const auto samples=[](float d){return unsigned(std::clamp(int(std::ceil(d/2.5f)),2,6));};
    r.count={samples(size.x),2,samples(size.y)};
    const auto edge=glm::min(size*.2f,glm::vec2(.45f));
    r.first={r.low.x+edge.x,floor+height*.15f,r.low.y+edge.y};
    r.last={r.high.x-edge.x,floor+height*.8f,r.high.y-edge.y};
    for(unsigned z=0;z<r.count.z;++z) for(unsigned y=0;y<2;++y) for(unsigned x=0;x<r.count.x;++x) {
        const auto p=glm::mix(r.first,r.last,glm::vec3(float(x)/(r.count.x-1),float(y),float(z)/(r.count.z-1)));
        // A small diffuse floor for light spilling through interior openings,
        // plus the solid angle and transmission of each exterior aperture.
        float level=.004f;
        glm::vec3 direction{};
        for(auto& window:r.apertures) {
            auto v=window.middle-p;
            auto d2=glm::dot(v,v);
            auto n=glm::normalize(v);
            auto projected=std::max(0.f,n.x*window.outward.x+n.z*window.outward.y);
            auto area=window.width*window.height;
            float share=window.transmission*area*projected/(6.2831853f*d2+area);
            direction+=n*share;
            level+=share;
        }
        r.light.push_back(RoomLight::pack(level,direction/level));
    }
}
}
RoomLight lighting(const building::Building& b,const building::kit::Frame& frame,const play::District* district) {
    using namespace building;
    std::vector<float> floors;
    std::vector<RoomLight::Room> rooms;
    std::vector<RainRoof::Slab> roofs;
    std::map<std::pair<int,int>,bool> doors;
    if(district) for(auto& f:district->features)
        if(f.building==b.request.building && f.kind==play::Kind::Door) doors[{f.floor,f.index}]=f.state.open;
    for(int level=0;level<int(b.floors.size());++level) {
        auto& floor=b.floors[level];
        const float y=kit::metres(floor.elevation),height=kit::metres(floor.height);
        floors.push_back(y);
        for(int k=0;k<int(floor.rooms.size());++k) {
            if(floor.outdoors(k))continue;
            RoomLight::Room r;
            r.storey=level;
            auto box=floor.rooms[k].box;
            r.low={kit::metres(box.x0),-kit::metres(box.y1)};
            r.high={kit::metres(box.x1),-kit::metres(box.y0)};
            if(glm::any(glm::lessThanEqual(r.high,r.low)))continue;
            roofs.push_back({r.low,r.high,y+height});
            auto opening=[&](int wall,int offset,int width,int sill,int h,float transmission) {
                const auto& w=floor.walls.at(wall);
                if(!floor.facade(w) || (w.low!=k && w.high!=k) || width<=0 || h<=0)return;
                auto axis=w.vertical()?glm::vec2(0,-1):glm::vec2(1,0);
                auto normal=w.vertical()?glm::vec2(1,0):glm::vec2(0,-1);
                if(w.high==k)normal=-normal;
                auto at=glm::vec2(kit::metres(w.x0),-kit::metres(w.y0))+axis*kit::metres(offset+width/2);
                r.apertures.push_back({{at.x,y+kit::metres(sill+h/2),at.y},normal,kit::metres(width),kit::metres(h),transmission});
            };
            for(auto& w:floor.windows)
                opening(w.wall,w.offset,w.width,w.sill,w.height?w.height:1400,w.pane==Pane::Shut?.68f:w.pane==Pane::Barred?.5f:1.f);
            for(int j=0;j<int(floor.doors.size());++j) {
                const auto& d=floor.doors[j];
                if(auto it=doors.find({level,j});it!=doors.end() && !it->second) continue;
                opening(d.wall,d.offset,d.width,0,2100,d.slides?.64f:1.f);
            }
            for(auto& f:floor.furniture) if(f.room==k && (f.type==FurnitureType::Wardrobe || f.type==FurnitureType::Fridge)) {
                auto a=f.box;
                r.occluders.push_back({{kit::metres(a.x0),y,-kit::metres(a.y1)},
                                       {kit::metres(a.x1),y+1.85f,-kit::metres(a.y0)},.9f});
            }
            illuminate(r,y,height);
            rooms.push_back(std::move(r));
        }
    }
    if(rooms.empty())return {};
    floors.push_back(floors.back()+kit::metres(b.floors.back().height));
    RoomLight result(frame.origin,frame.turn,floors,rooms);
    result.addRoof(RainRoof(roofs));
    return result;
}
} // namespace be::world
