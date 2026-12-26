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
// UV1 goes from the petiole to the tip so only the blade moves in wind.
// The two halves fold across the midrib. A little cup catches light on
// alternate sides without one plane of opaque foliage against the wall.
void blade(Builder& b,V foot,V axis,float length,float width,V green,bool simple){
    const V side=glm::normalize(glm::cross(Z,axis));
    const V tip=foot+axis*length;
    for(float s:{1.f,-1.f}){
        const V flank=foot+axis*(length*.33f)+side*(s*width);
        const V normal=-s*glm::normalize(Z+side*(s*.45f)+axis*.12f);
        const auto color=green*(s>0?1.f:.87f);
        const auto crease=green*1.18f;
        const V shoulder=foot+axis*(length*.017f)+side*(s*width*.71f)+Z*(.021f*length);
        if(simple){
            const std::array<glm::vec2,4> uv{{{8,0},{8+s,.12f},{8+s,.4f},{8,1}}};
            b.soft(Surface::Creeper,{foot,shoulder,flank,tip},{normal,normal,normal,normal},axis,
                   {color*.68f,color*.84f,color,color*1.09f},&uv);
            continue;
        }
        const auto rib=[&](float t){
            return foot+axis*(length*t)+Z*(.083f*length*std::sin(3.141593f*t));
        };
        const V mid=rib(.31f),lower=rib(.67f);
        const V ear=foot+axis*(length*.113f)+side*(s*width*.938f)+Z*(length*.023f);
        const V curl=foot+axis*(length*.628f)+side*(s*width*.715f)-Z*(.047f*length);
        const V base=foot-axis*(length*.048f)+side*(s*width*.49f);
        const V roll=-s*glm::normalize(Z+side*(s*.39f)+axis*.46f);
        const std::array<glm::vec2,4> root{{{8,0},{8+s*.49f,.02f},{8+s*.938f,.113f},{8,.31f}}},
            upper{{{8,.31f},{8+s*.938f,.113f},{8+s,.33f},{8,.67f}}},
            end{{{8,.67f},{8+s,.33f},{8+s*.715f,.628f},{8,1}}};
        b.soft(Surface::Creeper,{foot,base,ear,mid},{normal,normal,normal,normal},axis,
               {color*.58f,color*.74f,color*.89f,crease},&root);
        b.soft(Surface::Creeper,{mid,ear,flank,lower},{normal,normal,roll,roll},axis,
               {crease,color*.89f,color,crease},&upper);
        b.soft(Surface::Creeper,{lower,flank,curl,tip},{roll,roll,roll,roll},axis,
               {crease,color,color*.88f,green*1.04f},&end);
    }
}

uint32_t creeper(Library& library,Growth growth,int variant){
    const int form=variant&7;
    return library.shape({194,int(growth),form},[&](Builder& b){
        b.solid=false;
        const bool up=growth==Growth::Climbing,tuft=growth==Growth::Tuft;
        const float tall=tuft?.34f+.035f*form:up?1.88f+.169f*form:.54f+.129f*form;
        for(int level=0;level<2;++level){
            if(level)b.plainer(.029f);
            det::Rng dice(det::child(0x8ec1u+uint32_t(growth),uint32_t(form)));
            const auto pick=[&](){return float(dice.below(1024))/1024.f;};
            const int shoots=tuft?10:up?5:7;
            for(int j=0;j<shoots;++j){
                const float fan=2.f*float(j)/float(shoots-1)-1.f;
                const float reach=tall*(.84f+.16f*pick())*(1.f-std::abs(fan)*(.23f+.52f*pick()));
                const float phase=pick()*6.2831853f;
                const float reachX=fan*(tuft?.28f:up?.22f:.4f);
                const int nodes=std::max(3,int(reach*(tuft?9.f:up?6.4f:9.f)));
                const auto at=[&](float u){
                    float x=reachX*(tuft?u:up?.21f+.72f*u:.58f+.42f*u)+(.014f+.045f*u)*std::sin(phase+u*7.2f);
                    float y=reach*u*(up||tuft?1.f:-1.f);
                    float z=.014f+.02f*std::cos(phase+u*9.f)+.023f*(1.f-fan*fan);
                    if(tuft)z+=.15f*u,y-=u*u*.16f;
                    if(!up&&!tuft)z+=.061f*std::sin(u*3.14159f);
                    return V{x,y,std::max(.008f,z)};
                };
                V last=at(0);
                for(int i=1;i<=nodes;++i){
                    const float u=float(i)/nodes;
                    const V next=at(u);
                    b.tint={.079f,.084f,.028f};
                    if(!level)b.rod(Surface::Creeper,last,next,.006f-.0037f*u,4);
                    for(float sign:{1.f,-1.f}){
                        const float roll=pick(),a=pick(),tilt=pick(),hue=pick(),dry=pick();
                        if(roll<.12f || (level&&(i+j+int(sign>0))%2))continue;
                        const V foot=glm::mix(last,next,.10f+.85f*a);
                        const float size=(.069f+.077f*roll)*(1.f-.33f*u)*(level?1.25f:1.f);
                        const auto axis=glm::normalize(V(sign*(.53f+.45f*a),tuft?.52f+tilt:tilt*1.35f-.96f,
                                                         .22f+.43f*std::sin(tilt*3.14f)));
                        const V green=dry<.054f?V(.152f,.099f,.038f):glm::mix(V(.021f,.046f,.012f),V(.103f,.174f,.038f),hue*hue);
                        blade(b,foot,axis,size,size*(tuft?.19f:.38f),green*(.71f+.39f*u),level!=0);
                    }
                    last=next;
                }
            }
        }
    });
}
uint32_t runner(Library& lib,int variant){
    return lib.shape({195,variant},[&](Builder& b){
        b.solid=false;
        for(int level=0;level<2;++level){
            if(level)b.plainer(.031f);
            det::Rng rng(det::child(0x1bad,variant));
            const auto pick=[&]{return .001f*rng.below(1000);};
            const float phase=pick()*6.28f;
            const auto branch=[&](float u){
                return V{1.83f*(u-.5f),.046f*std::sin(phase+u*12.f)-.023f,.014f+.018f*std::cos(phase+u*19.f)};
            };
            V last=branch(0);
            for(int j=1;j<=19;++j){
                const float u=j/19.f;
                V at=branch(u);
                b.tint={.048f,.062f,.018f};
                b.rod(Surface::Creeper,last,at,.007f,4);
                last=at;
                const float fork=pick();
                const int nodes=1+int(pick()*5.f+3.8f*std::sin(3.14159f*u)*fork);
                for(int k=0;k<nodes;++k){
                    const float t=float(k)/nodes;
                    const V end=at+V(.051f*std::cos(phase+fork*8.f+1.3f*k),-.072f-.045f*pick(),.023f*std::sin(k*1.7f+u*15.f));
                    b.tint={.036f,.052f,.015f};
                    if(!level)b.rod(Surface::Creeper,at,end,.0045f-.002f*t,4);
                    for(float side:{-1.f,1.f}){
                        const float size=(.089f+.071f*pick())*(1.f-.39f*t);
                        const float spread=pick(),slope=pick(),turn=pick();
                        const auto axis=glm::normalize(V(side*(.58f+.36f*spread),slope-.92f,.23f+.48f*turn));
                        const float shade=pick();
                        const auto green=glm::mix(V(.018f,.051f,.013f),V(.112f,.192f,.056f),shade*shade);
                        if(level && ((k+j)%2==0)==(side>0))continue;
                        blade(b,glm::mix(at,end,side<0?.16f:.65f),axis,size*(level?1.27f:1.f),.45f*size,green,level!=0);
                    }
                    at=end;
                }
            }
        }
    });
}
} // namespace be::building::kit
