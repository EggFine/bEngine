#include "Modules/BuildingKit/Ivy.hpp"
#include "Modules/BuildingKit/Builder.hpp"
#include "Core/Deterministic.hpp"
#include <algorithm>
#include <cmath>

namespace be::building::kit {
namespace {
using V = glm::vec3;
constexpr V X{1,0,0}, Y{0,1,0}, Z{0,0,1};
constexpr glm::vec2 directions[] = {{1,0},{0,1},{-1,0},{0,-1}};

// A shallow crease runs down each leaf, with two basal lobes and a pointed tip.
void leaf(Builder& b,V petiole,float sign,float length,float dip,V tint) {
    const V axis=glm::normalize(V(sign,dip,.39f));
    const V across=glm::normalize(glm::cross(Z,axis));
    const V tip=petiole+axis*length;
    const V mid=petiole+axis*(.38f*length)+Z*(.095f*length);
    const auto half=[&](float side) {
        const V shoulder=petiole+length*(axis*.071f+across*(side*.325f));
        const V outside=petiole+length*(axis*.423f+across*(side*.398f));
        b.tint=tint*(side>0?.86f:1.07f);
        const V a=side>0?mid:shoulder,c=side>0?shoulder:mid;
        b.face(Surface::Cloth,petiole,a,outside,c,axis);
        b.face(Surface::Cloth,mid,side>0?tip:outside,side>0?outside:tip,mid,axis);
        b.tint*=.7f;
        b.face(Surface::Cloth,petiole,c,outside,a,axis);
        b.face(Surface::Cloth,mid,side>0?outside:tip,side>0?tip:outside,mid,axis);
    };
    half(1);
    half(-1);
}

uint32_t vine(Library& library,int mm,int variety) {
    return library.shape({193,mm,variety},[&](Builder& b) {
        b.solid=false;
        const float width=metres(mm);
        det::Rng dice(det::child(0x1a91,variety));
        const auto pick=[&] { return float(dice.below(100))*.01f; };
        const float tall=variety<2?.32f+.25f*pick():.88f+float(variety-2)*.21f;
        // Keep a damp tide mark under the stems. Its top follows the joints
        // and the irregular gaps between root clusters.
        b.tint={.037f,.054f,.015f};
        auto start=V(-width*.5f,0,.0025f);
        float height=.04f+.25f*pick();
        for(int i=1;i<=7;++i){
            const auto end=start+X*(width/7.f);
            const float next=.055f+.35f*pick();
            b.stain({start,end,end+Y*next,start+Y*height},{.74f,.74f,0,0},X);
            start=end;
            height=next;
        }
        const float lean=pick()>.5f?1.f:-1.f;
        for(int stem=0;stem<3;++stem){
            const float reach=tall*(stem==0?1.f:stem==1?.54f:.31f);
            const float root=(float(stem)-1.f)*.158f*width*lean;
            const float phase=pick()*6.2832f;
            V at{root,.002f,.009f};
            const int n=3+int(reach*9);
            for(int i=1;i<=n;++i){
                const float u=float(i)/float(n);
                const float x=root+width*(.186f*std::sin(u*7.8f+phase)+.086f*(pick()-.5f));
                const V next{x,u*reach,.007f+.003f*float(stem)+.013f*pick()};
                b.tint={.066f,.076f,.019f};
                b.rod(Surface::Board,at,next,.0051f-.003f*u,5);
                for(float side:{-1.f,1.f}){
                    if(i>2&&dice.chance(1,5))continue;
                    const V tip=glm::mix(at,next,.13f+.76f*pick())+V(.022f*side,.014f,.019f);
                    const float size=(.082f+.073f*pick())*(1.f-.47f*u);
                    const V colour=glm::mix(V(.028f,.062f,.014f),V(.131f,.21f,.036f),pick());
                    b.tint=colour*.7f;
                    b.rod(Surface::Board,glm::mix(at,next,.46f),tip,.0024f,4);
                    leaf(b,tip,side,size,i==1?.09f+pick():pick()*.99f-.72f,colour);
                }
                at=next;
            }
        }
    });
}
} // namespace

void arcadeIvy(Library& library,const Building& building,std::vector<Instance>& pieces) {
    if(building.empty()||building.request.kind!=Kind::Shophouse)return;
    const auto parts=components(building);
    const size_t count=pieces.size();
    for(size_t i=0;i<count;++i){
        const auto column=pieces[i];
        if(column.floor!=building.ground||size_t(column.component)>=parts.size())continue;
        const auto& part=parts[size_t(column.component)];
        if(part.part!=Part::Column)continue;
        // At a shared plot line the actual post can be narrower than its plan.
        // Collision vertices survive Library::release, including on a cache hit.
        V half{};
        for(const auto p:library.shapes()[column.shape].points)half=glm::max(half,glm::abs(p));
        if(half.y<2.f||std::min(half.x,half.z)<.048f)continue;
        det::Rng rng(det::child(building.request.building,part.box.x0,part.box.y0));
        const int main=int(rng.below(8));
        for(int j=0;j<2;++j){
            const int side=(int(part.facing)+(j==0?0:rng.below(2)?1:3))%4;
            const float width=2.f*(side%2?half.z:half.x);
            Instance plant;
            plant.floor=column.floor;
            plant.turn=directions[side];
            plant.position=column.position+rotate(plant.turn,Z)*(side%2?half.x:half.z);
            plant.shape=vine(library,int(std::lround(width*1000)),j==0?main:main%3);
            plant.reach=38;
            pieces.push_back(plant);
        }
    }
}
} // namespace be::building::kit
