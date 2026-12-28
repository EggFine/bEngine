#include "Runtime/District.hpp"
#include "Core/Deterministic.hpp"
#include "Modules/BuildingKit/Furnishing.hpp"
#include <algorithm>
#include <cmath>

namespace be::play {
namespace {
namespace kit=building::kit;
glm::dvec3 base(world::ChunkPos c) { return {64.*c.x,0,-64.*c.z}; }
glm::vec3 middle(building::Rect r,int height) {
    return {float(r.x0+r.x1)*.0005f,float(height)*.001f,-float(r.y0+r.y1)*.0005f};
}
}
void streets(District& d,const world::mesh::TileMesh& m) {
    using S=world::mesh::Surface;
    std::set<std::pair<int,int>> cells;
    auto sample=[&](glm::vec3 p) {
        if (cells.emplace(int(std::floor(p.x/2)),int(std::floor(p.z/2))).second)
            d.node(base(d.chunk)+glm::dvec3(p),Area::Street);
    };
    for (const auto& r:m.ranges) {
        if (r.surface!=S::Lane && r.surface!=S::Asphalt && r.surface!=S::Pavement && r.surface!=S::Yard) continue;
        for (auto k=r.firstIndex;k<r.firstIndex+r.indexCount;k+=3) {
            auto a=m.vertices[m.indices[k]].position;
            auto b=m.vertices[m.indices[k+1]].position;
            auto c=m.vertices[m.indices[k+2]].position;
            sample((a+b+c)/3.f);
            for(int edge=0;edge<3;++edge) {
                int count=std::clamp(int(std::ceil(glm::distance(a,b)/3)),1,32);
                for(int i=0;i<count;++i) sample(glm::mix(a,b,float(i)/count));
                std::swap(a,b); std::swap(b,c);
            }
        }
    }
}

std::vector<kit::Instance> populate(District& d,const Changes& changes,kit::Library& library,
                                    building::Building& b,const kit::Frame& frame,const world::mesh::TileMesh& terrain) {
    using namespace building;
    const auto seed=b.request.building;
    auto id=[&](Kind kind,int floor,int index) { return det::child(det::child(seed,uint64_t(kind)),floor,index); };
    auto world=[&](glm::vec3 p){return base(d.chunk)+glm::dvec3(kit::place(frame,p));};
    auto add=[&](Kind kind,int floor,int index,Rect box,int bottom,int top,State state) -> Feature& {
        auto k=id(kind,floor,index);
        if (auto it=changes.find(k);it!=changes.end()) state=it->second;
        const glm::vec3 half=glm::max(glm::vec3(box.width(),top-bottom,box.depth())*.0005f,glm::vec3(.12f));
        d.features.push_back({k,kind,seed,floor,index,world(middle(box,(bottom+top)/2)),half,frame.turn,state});
        return d.features.back();
    };
    std::vector<std::vector<uint32_t>> rooms(b.floors.size());
    for (size_t level=0;level<b.floors.size();++level) {
        const auto& floor=b.floors[level];
        for(const auto& room:floor.rooms)
            rooms[level].push_back(d.node(world(middle(room.box,floor.elevation)),Area::Room));
    }
    const auto parts=components(b);
    std::map<int,State> leaves;
    for (size_t i=0;i<parts.size();++i) {
        const auto& c=parts[i];
        if (c.floor<0 || c.source<0 || size_t(c.floor)>=b.floors.size()) continue;
        auto& f=b.floors[c.floor];
        if(c.part==Part::Window) {
            auto& w=f.windows.at(c.source);
            if(w.pane==Pane::Barred) continue;
            auto s=add(Kind::Window,c.floor,c.source,c.box,c.bottom,c.top,
                       {w.pane!=Pane::Shut,false,w.pane==Pane::Broken}).state;
            w.pane=s.broken?Pane::Broken:s.open?Pane::Open:Pane::Shut;
        }
        if(c.part!=Part::Door && c.part!=Part::Gate && c.part!=Part::Opening) continue;
        const auto& door=f.doors.at(c.source);
        const auto& wall=f.walls.at(door.wall);
        const bool outside=door.from==Outside || door.to==Outside;
        const auto at=middle(c.box,f.elevation);
        Id gate=0;
        if(door.leaf && !door.slides && c.part!=Part::Opening) {
            auto& feature=add(Kind::Door,c.floor,c.source,c.box,c.bottom,c.top,{!outside});
            gate=feature.id;
            feature.exterior=outside;
            feature.node=uint32_t(d.nodes.size());
            leaves[int(i)]=feature.state;
        }
        const auto threshold=d.node(world(at),Area::Threshold,gate);
        for(auto room:{door.from,door.to}) {
            if(room!=Outside) d.link(threshold,rooms[c.floor].at(room));
            else if(c.floor==b.ground) {
                auto out=wall.vertical()?glm::vec3(1,0,0):glm::vec3(0,0,-1);
                if (wall.low==Outside) out=-out;
                // The level pad can meet a tall retaining wall along a side
                // or rear entrance. Do not connect through that wall, or
                // spawn a character inside a neighbouring hillside.
                auto p=kit::place(frame,at+out*1.25f);
                const float pad=p.y-kit::metres(kit::plinth(b));
                bool walkable=true;
                for(float distance:{.14f,.55f,.95f,1.25f}) {
                    auto sample=kit::place(frame,at+out*distance);
                    p.y=terrain.height(sample.x,sample.z);
                    if(std::abs(p.y-pad)>.35f) walkable=false;
                }
                if(walkable) d.link(threshold,d.node(base(d.chunk)+glm::dvec3(p),Area::Entry));
            }
        }
    }
    for (const auto& stairs:kit::stairs(b)) {
        auto flight=b.flights.at(stairs.flight);
        uint32_t prev=rooms.at(flight.floor).at(flight.lower);
        for (auto p:stairs.path()) {
            auto next=d.node(world(p),Area::Stair);
            d.link(prev,next);
            prev=next;
        }
        d.link(prev,rooms.at(flight.floor+1).at(flight.upper));
    }
    auto pieces=kit::assemble(library,b);
    std::erase_if(pieces,[&](kit::Instance& piece) {
        if (piece.swing==0 || !leaves.contains(piece.component)) return false;
        auto s=leaves.at(piece.component);
        if (!s.open) piece.turn=kit::turned(piece.turn,{std::cos(piece.swing),std::sin(piece.swing)});
        return s.broken;
    });
    for (int l=0;l<int(b.floors.size());++l) {
        const auto& floor=b.floors[l];
        for (int k=0;k<int(floor.furniture.size());++k) {
            const auto& f=floor.furniture[k];
            using T=FurnitureType;
            if (f.type!=T::Wardrobe && f.type!=T::Desk && f.type!=T::ShoeCabinet && f.type!=T::Fridge &&
                f.type!=T::Shelf && f.type!=T::Clutter && f.type!=T::Counter) continue;
            const auto m=kit::furniture(library,kit::furnitureMake(b,l,k));
            const auto kind=m.holds?Kind::Storage:Kind::Prop;
            auto& feature=add(kind,l,k,f.box,floor.elevation,floor.elevation+int(1000*m.height),
                              {false,false,false,m.holds?1:0});
            feature.node=rooms[l].at(f.room);
            if (feature.state.broken) continue;
            for(int j=0;j<int(m.parts.size());++j)
                pieces.push_back(kit::opened(b,l,k,m.parts[j],j,feature.state.open?1.f:0.f));
        }
    }
    return pieces;
}
} // namespace be::play
