#include "Modules/BuildingKit/SoftGoods.hpp"
#include "Modules/BuildingKit/Joinery.hpp"
#include "Core/Deterministic.hpp"
#include <algorithm>
#include <cmath>

namespace be::building::kit {
namespace {
using V=glm::vec3;
constexpr V X{1,0,0},Y{0,1,0},Z{0,0,1};
constexpr V colours[]={{.158f,.236f,.218f},{.237f,.313f,.342f},{.473f,.356f,.218f},
                       {.361f,.187f,.131f},{.311f,.308f,.216f},{.428f,.39f,.308f}};
constexpr V flax{.58f,.515f,.397f};

void panel(Bench& k,float side,float from,float height,float width,int colour,bool tied) {
    auto& b=k.b;
    const int seams=k.level?8:20;
    const float amplitude=k.level?.024f:.029f;
    // Heights run down from the pole. At the tie the folds gather towards
    // the jamb and rest against the plaster. The bottom flares out again.
    const auto point=[&](int i,float t) {
        const float u=float(i)/float(seams);
        const float wave=std::cos(u*25.132741f);
        const float pull=tied?std::max(0.f,1.f-std::abs(t-.63f)*2.73f):.08f*t;
        const float w=width*(1.f-.61f*pull+.096f*t);
        const float x=side*(from-w*u-.042f*pull+.011f*t*wave);
        const float y=-height*t+.011f*t*std::sin(8.f*u+side)+.009f*wave*t;
        return V(x,y,wave*amplitude*(1.f-.51f*pull)-.028f*pull+.014f*t*u);
    };
    constexpr float rows[]{0,.037f,.093f,.29f,.49f,.598f,.623f,.65f,.72f,.88f,.923f,.94f,.982f,1};
    for(int j=0;j<13;++j){
        const float t=rows[j],s=rows[j+1];
        const bool band=(j==1||j==10||j==12);
        V dye=band?glm::mix(colours[colour],flax,.57f):colours[colour];
        if(tied&&(j==5||j==6))dye=V(.29f,.163f,.057f);
        for(int i=0;i<seams;++i){
            const int a=side>0?i:i+1,c=side>0?i+1:i;
            const auto p=point(a,t),q=point(c,t),r=point(c,s),z=point(a,s);
            const float fold=.86f+.24f*std::cos(25.132741f*(float(i)+.5f)/float(seams));
            b.tint=dye*fold;
            b.face(Surface::Textile,p,q,r,z,-X);
            b.face(Surface::Textile,q,p,z,r,X);
        }
    }
    if(!k.level)for(int i=0;i<5;++i){
        const float x=side*(from-width*(float(i)+.08f)*.235f);
        k.board({Surface::Textile,colours[colour]},{x-.014f,-.032f,-.009f},{x+.014f,.049f,.011f});
    }
}

// A bound cotton mat. Use a single grid of patches rather than floating
// off-white lines over the cloth. In particular, no coplanar decals.
uint32_t rug(Library& library,int width,int depth,int colour) {
    return library.shape({195,width,depth,colour},[&](Builder& b){
        b.solid=false;
        const float w=metres(width)*.5f,d=metres(depth)*.5f;
        const V ground=colours[colour]*.66f;
        const V thread=glm::mix(flax,ground,.31f);
        const auto patch=[&](float a,float c,float z,float end,V tint){
            b.tint=tint;
            b.quad(Surface::Textile,{a,.004f,end},X,-Z,c-a,end-z);
        };
        const auto border=[&](float a,float c,V tint){
            patch(-w+a,w-a,-d+a,-d+c,tint);
            patch(-w+a,w-a,d-c,d-a,tint);
            for(float side:{-1.f,1.f})
                patch(side<0?-w+a:w-c,side<0?-w+c:w-a,-d+c,d-c,tint);
        };
        border(0,.025f,ground*.52f);
        border(.025f,.038f,thread);
        border(.038f,.052f,ground);
        border(.052f,.060f,thread*.81f);
        border(.060f,.106f,ground*.72f);
        border(.106f,.116f,thread*.92f);
        const float h=w-.116f,l=d-.116f;
        const int count=std::max(3,int(w*8));
        // Broad and narrow yarns fade differently along the warp.
        for(int i=0;i<count;++i){
            const float a=h*(2.f*float(i)/float(count)-1.f),c=h*(2.f*float(i+1)/float(count)-1.f);
            const float gap=std::min(.014f,.08f*(c-a));
            patch(a,a+gap,-l,l,glm::mix(ground,thread,.19f));
            patch(a+gap,c,-l,l,ground*(i%2?.98f:1.06f));
        }
        for(int side:{-1,1})for(int i=0;i<int(depth/31);++i){
            const float z=-d+.009f+.031f*float(i);
            const float end=w+.025f+.003f*float((i*7)%6);
            patch(side<0?-end:w,side<0?-w:end,z,z+.018f,thread*(i%2?.72f:.86f));
        }
    });
}
} // namespace

std::optional<Instance> sideCurtains(Library& library,const Building& b,const Fitting& fit) {
    if(fit.type!=Fixture::Sash||fit.host!=Host::Window||
       (fit.wear!=wear::Plain&&fit.wear!=wear::Smashed)||style::fixed(fit.style))return {};
    const auto& f=b.floors[size_t(fit.floor)];
    const auto& v=f.windows[size_t(fit.source)];
    const auto& wall=f.walls[size_t(v.wall)];
    const bool low=f.outdoors(wall.low);
    const int inside=low?wall.high:wall.low;
    if(inside<0)return {};
    const auto& r=f.rooms[size_t(inside)];
    if(r.type!=RoomType::Living&&r.type!=RoomType::Dining&&r.type!=RoomType::Bedroom)return {};
    const int rise=fit.top-fit.bottom;
    if(v.width<960||rise<950||fit.top-f.elevation+155>=f.height)return {};
    const auto seed=det::child(b.request.building,f.elevation,r.household);
    const int colour=int(det::child(seed,42)%6);
    // Openings.cpp folds both leaves of every open pane into the room.
    const bool swings=v.pane==Pane::Open;
    // The local Z axis faces into the room. Project both free margins onto
    // its X axis so a neighbouring door or an inward-opening pane stays clear.
    const auto turn=wall.vertical()?glm::vec2(0,low?1:-1):glm::vec2(low?-1:1,0);
    int before=v.offset,after=wall.length()-v.offset-v.width;
    const auto limit=[&](const auto& opening){
        if(opening.wall!=v.wall)return;
        if(opening.offset<v.offset)before=std::min(before,v.offset-opening.offset-opening.width);
        if(opening.offset>v.offset)after=std::min(after,opening.offset-v.offset-v.width);
    };
    for(const auto& o:f.doors)limit(o);
    for(const auto& o:f.windows)limit(o);
    if(wall.vertical()?!low:low)std::swap(before,after);
    const auto margin=[](int gap){return std::clamp((gap-112)/20,0,11)*20;};
    const int left=margin(before),right=margin(after);
    const int tucked=swings?45:0;
    const bool l=(!swings||left>=140)&&fit.wear!=wear::Smashed;
    const bool u=(!swings||right>=140);
    if(!l&&!u)return {};
    const int length=rise+std::min(174,std::max(0,fit.bottom-f.elevation-65));
    const int mask=int(l)+2*int(u);
    const bool tied=det::child(seed,fit.source,71)%4!=0;
    Instance prop;
    prop.floor=fit.floor;prop.turn=turn;prop.reach=32;
    const int offset=v.offset+v.width/2;
    prop.position=V(metres(wall.x0+(wall.vertical()?0:offset)),metres(fit.top+84),
                    -metres(wall.y0+(wall.vertical()?offset:0)))+rotate(turn,Z)*(.5f*metres(wall.thickness)+.093f);
    prop.shape=cut(library,{194,v.width,length,colour,left,right,mask,tucked,int(tied)},[&](Bench& k){
        const float half=metres(v.width)*.5f,from=half+metres(left),to=half+metres(right);
        const Stuff brass{Surface::Board,{.145f,.093f,.057f}};
        k.rod(brass,{-from-.021f,.031f,0},{to+.021f,.031f,0},.014f,8);
        for(float x:{-from+.034f,to-.034f})k.rod(brass,{x,.03f,0},{x,.03f,-.105f},.012f,6);
        const float overlap=std::min(.19f,half*.273f);
        if(l)panel(k,-1,from,metres(length),swings?metres(left-tucked):overlap+metres(left),colour,tied);
        if(u)panel(k,1,to,metres(length),swings?metres(right-tucked):overlap+metres(right),colour,tied);
    });
    return prop;
}

std::optional<Instance> floorCovering(Library& library,const Building& b,int floor,int room) {
    const auto& f=b.floors[size_t(floor)];
    const auto& r=f.rooms[size_t(room)];
    if(r.type!=RoomType::Living&&r.type!=RoomType::Dining&&r.type!=RoomType::Bedroom)return {};
    const auto seed=det::child(b.request.building,f.elevation,r.household);
    // Work in the actual furniture axes, not in the lot's world rotation.
    // A small room gets a bedside runner or a shorter mat, not a cut-off rug.
    using enum FurnitureType;
    for(const auto type:{Sofa,Table,Bed,SingleBed})for(int i=0;i<int(f.furniture.size());++i){
        const auto& item=f.furniture[size_t(i)];
        if(item.type!=type||item.room!=room)continue;
        const auto frame=furnitureFrame(b,floor,i);
        const auto m=furnitureMake(b,floor,i);
        const bool bed=type==Bed||type==SingleBed;
        for(int small=0;small<2;++small){
            const int w=bed?1320:small?1500:1880,d=bed?540:small?850:1240;
            const float offset=type==Table?.5f*metres(m.depth):metres(m.depth+d/2)-.1f;
            const V mid=place(frame,Z*offset);
            const auto along=glm::abs(rotate(frame.turn,X))*float(w/2)+glm::abs(rotate(frame.turn,Z))*float(d/2);
            const auto x=int(std::lround(mid.x*1000)),y=int(std::lround(-mid.z*1000));
            const Rect box{x-int(along.x),y-int(along.z),x+int(along.x),y+int(along.z)};
            if(box.x0<r.box.x0+178||box.x1>r.box.x1-178||box.y0<r.box.y0+178||box.y1>r.box.y1-178)continue;
            bool obstructed=false;
            for(const auto& other:f.furniture){
                if(&other==&item||other.type==Table||other.room!=room)continue;
                const auto overlap=intersect(other.box,box);
                if(!overlap.empty()&&std::min(overlap.width(),overlap.depth())>195){obstructed=true;break;}
            }
            if(obstructed)continue;
            Instance prop;
            prop.floor=floor;prop.position=mid;prop.turn=frame.turn;prop.reach=27;
            prop.shape=rug(library,w,d,int(det::child(seed,16,room)%6));
            return prop;
        }
    }
    return {};
}
} // namespace be::building::kit
