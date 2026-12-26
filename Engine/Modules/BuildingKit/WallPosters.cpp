#include "Modules/BuildingKit/WallPosters.hpp"
#include "Modules/BuildingKit/Builder.hpp"
#include "Core/Deterministic.hpp"
#include <algorithm>

namespace be::building::kit {
namespace {
using V = glm::vec3;
constexpr V X{1,0,0}, Y{0,1,0};
constexpr V pigments[]{{.43f,.052f,.028f}, {.035f,.132f,.21f}, {.11f,.205f,.159f}, {.28f,.125f,.04f}};
constexpr int PosterPiece = 191;

uint32_t print(Library& library, unsigned ink, int wear) {
    return library.shape({PosterPiece, int(ink), wear}, [&](Builder& b) {
        b.solid = false;
        constexpr auto paper = Surface::Signboard;
        const V stock = V(.94f,.846f,.624f) * (1.f - .039f*float(wear));
        const auto rect = [&](float x,float y,float w,float h,float z,V tint) {
            b.tint = tint;
            b.quad(paper, {x,y,z}, X,Y,w,h);
        };
        // A backing of old adhesive and a crooked remnant underneath.
        rect(-.225f,-.29f,.46f,.595f,.003f,stock*.55f);
        if (wear&1) rect(-.253f,-.184f,.038f,.423f,.004f,stock*.77f);
        rect(-.225f,-.232f,.45f,.54f,.008f,stock);
        rect(-.225f,.164f,.45f,.144f,.009f,pigments[ink]);
        rect(-.198f,-.131f,.396f,.0045f,.009f,pigments[ink]*.75f);
        // Split the loose bottom into uneven strips, some peeling forward.
        for (int k=0;k<9;++k) {
            const float x=-.225f+.05f*float(k);
            const int cut = (k*7 + wear*3 + k*k) % 11;
            if (cut==1 && wear!=0) continue;
            const float y=-.314f+.004f*float(cut), z=.012f+.003f*float(cut);
            b.tint=stock*(.91f-.015f*float(cut));
            b.face(paper,{x,y,z},{x+.0495f,y+.012f,z*.83f},{x+.0495f,-.232f,.008f},{x,-.232f,.008f},X);
        }
        for (float x : {-.215f,.141f}) {
            b.tint=V(.71f,.568f,.349f);
            const float dip=x<0?-.012f:.01f;
            b.face(paper,{x,.284f,.012f},{x+.073f,.284f+dip,.012f},
                   {x+.073f,.326f+dip,.012f},{x,.326f,.012f},X);
        }
    });
}

struct Placement { V point; glm::vec2 turn; };
// Test the wall segment around a door in millimetres, including the
// mounting footprint of grilles, downpipes and other exterior fixtures.
std::optional<Placement> beside(const Floor& f, const Door& door, bool before,
                                std::span<const Fitting> fittings, int32_t height) {
    const auto& w=f.walls.at(size_t(door.wall));
    if (w.open || w.removed || w.fence || w.party) return {};
    const auto outdoors=[&](int32_t i) { return f.outdoors(i) || f.rooms[size_t(i)].type==RoomType::Arcade; };
    const bool low=outdoors(w.low);
    if (low==outdoors(w.high)) return {};
    const int32_t middle=door.offset+(before?-384:door.width+384);
    constexpr int32_t margin=286;
    if (middle-margin<100 || middle+margin>w.length()-100) return {};
    const auto overlaps=[&](const auto& item) {
        return item.wall==door.wall && item.offset<middle+margin && item.offset+item.width>middle-margin;
    };
    for (const auto& d:f.doors) if (overlaps(d)) return {};
    for (const auto& window:f.windows) if (overlaps(window)) return {};
    const int32_t side=low?-1:1;
    const int32_t x=w.x0+(w.vertical()?side*w.thickness/2:middle);
    const int32_t y=w.y0+(w.vertical()?middle:side*w.thickness/2);
    const int32_t dx=w.vertical()?55:margin,dy=w.vertical()?margin:55;
    for (const auto& h:fittings) {
        if (h.top<height-350 || h.bottom>height+350) continue;
        if (h.box.x0<x+dx && h.box.x1>x-dx && h.box.y0<y+dy && h.box.y1>y-dy) return {};
    }
    return Placement{{metres(x),metres(height),-metres(y)},
                     w.vertical()?glm::vec2(0,side):glm::vec2(-side,0)};
}
}

std::optional<WallPoster> wallPoster(Library& library,const Building& building,std::span<const Fitting> fittings,
                                      uint64_t seed,unsigned ink) {
    if (building.empty()) return {};
    const auto& floor=building.floors.at(size_t(building.ground));
    if (floor.doors.empty()) return {};
    det::Rng rng(seed);
    const size_t first=rng.below(uint32_t(floor.doors.size()));
    const int32_t height=floor.elevation+rng.range(1310,1560);
    for (size_t i=0;i<floor.doors.size();++i) {
        const auto& door=floor.doors[(i+first)%floor.doors.size()];
        const bool left=rng.below(2)==0;
        for (const bool before:{left,!left}) {
            const auto place=beside(floor,door,before,fittings,height);
            if (!place) continue;
            WallPoster poster;
            auto& sheet=poster.sheet;
            sheet.shape=print(library,ink%4,int(rng.below(4)));
            sheet.floor=building.ground;
            sheet.position=place->point;
            sheet.turn=place->turn;
            sheet.reach=55;
            constexpr float starts[]{.171f,.039f,-.075f,-.222f};
            constexpr float heights[]{.126f,.10f,.10f,.078f};
            for(size_t k=0;k<poster.lines.size();++k) {
                const auto corner=sheet.position+rotate(sheet.turn,{-.207f,starts[k],.014f});
                poster.lines[k]={corner,rotate(sheet.turn,X),Y,.414f,heights[k]};
            }
            return poster;
        }
    }
    return {};
}
} // namespace be::building::kit
