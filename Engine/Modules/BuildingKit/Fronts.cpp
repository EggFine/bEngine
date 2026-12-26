#include "Modules/BuildingKit/Fronts.hpp"
#include "Modules/BuildingKit/Builder.hpp"
#include "Modules/BuildingKit/Ivy.hpp"
#include "Core/Deterministic.hpp"

#include <algorithm>
#include <cmath>

namespace be::building::kit {
namespace {
using V=glm::vec3;
constexpr V X{1,0,0},Y{0,1,0},Z{0,0,1};
constexpr glm::vec2 direction[]={{1,0},{0,1},{-1,0},{0,-1}};
enum PartKey : int32_t { PierFinish=212, SillFinish, BracketSign, MeterBox, Drip, Fascia, RoofEdge, RoofAerial, OldCloth, Skirting, Chips };

// Dark glazed tile, lime, faded terracotta or blue stone. Keep neighbours
// related by estate, then let shop owners choose their own trim.
constexpr V glaze[]={{.042f,.142f,.119f},{.166f,.201f,.187f},{.256f,.112f,.059f},
                    {.057f,.108f,.156f},{.205f,.176f,.113f},{.124f,.141f,.082f}};
constexpr V rust{.172f,.071f,.028f}, iron{.073f,.068f,.053f}, lime{.57f,.51f,.41f};

// Centre of a face, at its lower edge. For a sash this is on the outside
// plaster. The same axes are used for side and rear elevations.
V anchor(const Fitting& f) {
    auto x=f.box.x0+f.box.x1,y=f.box.y0+f.box.y1;
    switch(f.facing){
    case Side::Front:y=2*f.box.y0;break;
    case Side::Back:y=2*f.box.y1;break;
    case Side::Left:x=2*f.box.x0;break;
    case Side::Right:x=2*f.box.x1;break;
    }
    return {metres(x)*.5f,metres(f.bottom),-metres(y)*.5f};
}
int width(const Fitting& f) {
    return f.facing==Side::Front || f.facing==Side::Back ? f.box.width() : f.box.depth();
}
// A strip of damp with an irregular, feathered edge. Centimetre-scale
// offsets are important on long street views and at grazing angles.
void runoff(Builder& b,float x,float y,float z,float width,float fall,int pattern,V colour){
    det::Rng rng(det::child(0x19feb,pattern));
    b.tint=colour;
    float prev=fall*.26f;
    for(int k=0;k<9;++k){
        const float next=fall*(.23f+.0076f*rng.below(100));
        const float left=x+width*(float(k)/9.f-.5f),right=left+width/9.f;
        const float a=.32f+.0031f*rng.below(100);
        if(fall>0)b.stain({V(left,y-prev,z),V(right,y-next,z),V(right,y,z),V(left,y,z)},{0,0,a,.47f},X);
        else b.stain({V(left,y,z),V(right,y,z),V(right,y-next,z),V(left,y-prev,z)},{.47f,a,0,0},X);
        prev=next;
    }
}

uint32_t pier(Library& lib,int mm,int depth,int high,int palette,int mark,int variant,bool burnt){
    return lib.shape({PierFinish,mm,depth,high,palette,mark,variant,burnt},[&](Builder& b){
        b.solid=false;
        const V dark=burnt?V(.032f,.026f,.022f):glaze[palette];
        const float w=metres(mm)*.5f,d=metres(depth)*.5f,h=metres(high);
        const float cap=variant&1?1.028f:.842f;
        const auto ring=[&](V color,float y,float size,float over){
            b.tint=color;
            b.box(Surface::Ceramic,{-w-over,y,-d-over},{w+over,y+size,d+over});
        };
        for(int level=0;level<2;++level){
            if(level)b.plainer(.036f);
            ring(dark*.54f,.002f,.126f,.029f);
            ring(dark*.69f,.128f,cap-.128f,.009f);
            ring(dark*.52f,cap,.047f,.021f);
            ring(burnt?iron:lime*.63f,cap+.047f,.019f,.016f);
            ring(dark*.83f,h-.197f,.061f,.019f);
            ring(burnt?iron:lime*.82f,h-.136f,.132f,.026f);
            if(level)continue;
            ring(dark*.53f,h-.075f,.021f,.031f);
            det::Rng dice(det::child(0x341u,variant+palette*17));
            for(int j=0;j<4;++j){
                const float half=j%2?d:w,plane=j%2?w:d;
                const glm::vec2 cs=direction[j];
                b.turn=glm::mat3(rotate(cs,X),Y,rotate(cs,Z));
                const int rows=variant&1?6:5;
                const int cols=std::max(1,int(std::round(half*2/.15f)));
                const float pitch=(cap-.128f)/rows,span=2*half/cols;
                for(int row=0;row<rows;++row)for(int col=0;col<cols;++col){
                    const V corner{-half+col*span+.002f,.128f+row*pitch+.003f,plane+.011f};
                    const float tone=.77f+.0045f*dice.below(100);
                    const bool missing=dice.chance(1,mark?8:22);
                    b.tint=missing?V(.175f,.145f,.105f):dark*tone;
                    b.quad(missing?Surface::Cloth:Surface::Ceramic,corner,X,Y,span-.004f,pitch-.006f);
                    if(missing){
                        b.tint=dark*.84f;
                        b.face(Surface::Ceramic,corner+Z*.001f,corner+V(span*.69f,0,.001f),corner+V(0,pitch*.75f,.001f),corner+V(0,pitch*.75f,.001f),X);
                    }
                }
                if(mark){
                    const float y=mark*.1f;
                    b.tint={.155f,.102f,.044f};
                    b.stain({V(-half,.045f,plane+.032f),V(half,.045f,plane+.032f),
                             V(half,y,plane+.032f),V(-half,y+.016f,plane+.032f)},{.12f,.17f,.51f,.55f},X);
                }
                if(j==0&&variant!=1&&!burnt){
                    // Torn, bleached layers of small notices, stapled to the post.
                    const float left=-half*.81f,y=1.26f+.09f*variant,a=std::min(.22f,half*1.43f);
                    const V p{left,y,plane+.006f};
                    b.tint={.42f,.358f,.236f};
                    b.face(Surface::Cloth,p,p+V(a,.055f,0),p+V(a,.296f,0),p+Y*.29f,X);
                    b.tint={.34f,.061f,.033f};
                    b.quad(Surface::Cloth,p+V(.009f,.222f,.001f),X,Y,a-.018f,.042f);
                    b.tint={.121f,.094f,.06f};
                    for(int line=0;line<6;++line)b.quad(Surface::Cloth,p+V(.01f,.096f+.019f*line,.001f),X,Y,(a-.026f)*(line%3==0?.72f:1.f),.007f);
                    b.tint={.51f,.436f,.335f};
                    b.face(Surface::Cloth,p+V(.036f,-.017f,.013f),p+V(a,.03f,.021f),p+V(a,.084f,.002f),p+V(.028f,.114f,.002f),X);
                }
                runoff(b,0,h-.19f,plane+.004f,half*1.98f,.72f,variant+j,burnt?V(.023f):V(.12f,.107f,.072f));
                b.turn=glm::mat3(1);
            }
        }
    });
}

// An old utility box, bolted to the sheltered side of a post. All of it
// stays against the post, including the remains of a torn door.
uint32_t meterBox(Library& lib,int height,int variant,bool stripped,bool charred){
    return lib.shape({MeterBox,height,variant,stripped,charred},[&](Builder& b){
        b.solid=false;
        const float h=metres(height);
        const V enamel=charred?V(.046f,.038f,.029f):variant&1?V(.208f,.246f,.201f):V(.178f,.212f,.234f);
        for(int level=0;level<2;++level){
            if(level)b.plainer(.024f);
            b.tint=enamel*.71f;
            b.box(Surface::Steel,{-.121f,1.252f,.007f},{.121f,1.692f,.127f});
            b.tint=iron;
            b.box(Surface::Steel,{-.132f,1.688f,0},{.132f,1.71f,.149f});
            b.tint=stripped?V(.019f,.022f,.018f):enamel;
            b.box(Surface::Steel,{-.108f,1.267f,.126f},{.108f,1.671f,.134f});
            b.tint=charred?iron:V(.23f,.218f,.169f);
            b.rod(Surface::Steel,{-.039f,1.71f,.053f},{-.039f,h-.147f,.053f},.018f,6);
            b.rod(Surface::Steel,{-.039f,h-.147f,.053f},{-.039f,h-.075f,0},.018f,6);
            if(level)continue;
            b.tint=rust;
            for(float x:{-.108f,.108f})for(float y:{1.294f,1.652f})
                b.rod(Surface::Steel,{x,y,.125f},{x,y,.146f},.009f,6,true);
            for(float y=1.82f;y<h-.2f;y+=.57f)
                b.box(Surface::Steel,{-.084f,y,.002f},{.009f,y+.018f,.076f});
            if(stripped){
                for(int k=0;k<3;++k){
                    const float x=(k-1)*.057f;
                    b.tint=lime*.53f;
                    b.box(Surface::Ceramic,{x-.019f,1.497f,.133f},{x+.019f,1.597f,.161f});
                    b.tint=k==0?rust:iron;
                    b.box(Surface::Steel,{x-.013f,1.512f,.16f},{x+.013f,1.553f,.174f});
                    V last{x,1.496f,.15f};
                    for(int j=1;j<=9;++j){
                        const float t=j/9.f;
                        const V end{x+.031f*std::sin(t*6.f+k),1.496f-t*(.33f+.093f*k),.153f+.029f*std::sin(t*3.14159f)};
                        b.rod(Surface::Steel,last,end,.005f,5);
                        last=end;
                    }
                }
                b.tint=enamel;
                b.face(Surface::Steel,{-.098f,1.265f,.135f},{.1f,1.265f,.135f},{.048f,1.393f,.201f},{-.109f,1.371f,.18f},X);
            }else{
                b.tint=iron*.4f;
                b.box(Surface::Steel,{-.074f,1.493f,.132f},{.074f,1.608f,.145f});
                b.tint=lime*.64f;
                b.quad(Surface::Ceramic,{-.065f,1.514f,.147f},X,Y,.13f,.072f);
                b.tint=iron;
                b.rod(Surface::Steel,{0,1.518f,.149f},{-.021f,1.56f,.149f},.0025f,4);
                for(int k=0;k<4;++k)b.quad(Surface::Steel,{-.059f,1.328f+k*.02f,.136f},X,Y,.11f,.008f);
            }
            runoff(b,-.045f,1.253f,.005f,.144f,.364f,variant,rust);
        }
    });
}

uint32_t cornice(Library& lib,int mm,int palette,bool burnt){
    return lib.shape({Fascia,mm,palette,burnt},[&](Builder& b){
        b.solid=false;
        const float w=metres(mm)*.5f;
        b.tint=burnt?iron:glaze[palette];
        b.box(Surface::Ceramic,{-w,.014f,-.002f},{w,.148f,.038f});
        b.tint=burnt?V(.057f):lime*.81f;
        b.box(Surface::Ceramic,{-w,.148f,-.002f},{w,.208f,.069f});
        b.tint=iron;
        b.box(Surface::Steel,{-w,.026f,.038f},{w,.041f,.046f});
        if(w<.9f)return;
        // Conduit and loose service wire below the fascia. No part hangs
        // into the pedestrian's headroom, even on a very wide span.
        b.tint=iron*.39f;
        V last{-w,.047f,.063f};
        const float sag=.067f+.029f*(palette%4);
        for(int k=1;k<=16;++k){
            const float t=k/16.f;
            const V next{w*(2*t-1),.047f-sag*4*t*(1-t),.063f+.018f*std::sin(t*6.28f)};
            b.rod(Surface::Steel,last,next,.011f,5);
            last=next;
        }
        b.plainer(.029f);
        b.tint=burnt?iron:glaze[palette];
        b.box(Surface::Ceramic,{-w,.014f,-.002f},{w,.148f,.038f});
        b.tint=burnt?V(.057f):lime*.82f;
        b.box(Surface::Ceramic,{-w,.148f,-.002f},{w,.208f,.069f});
    });
}

// The bracket and frame are a single piece. The inset paint ends 4 mm
// behind the lettering planes. A failed box leaves only rails and a lead.
uint32_t bladeBox(Library& lib,int palette,int length,bool gutted,int variant){
    return lib.shape({BracketSign,palette,length,gutted,variant},[&](Builder& b){
        b.solid=false;
        const float h=metres(length),a=.126f,d=.642f;
        const V colour=glaze[palette];
        for(int level=0;level<2;++level){
            if(level)b.plainer(.028f);
            b.tint=iron;
            b.box(Surface::Steel,{-.071f,.015f,-.039f},{.071f,h-.01f,.035f});
            for(float y:{.042f,h-.085f})b.box(Surface::Steel,{-.025f,y,.026f},{.025f,y+.04f,d+.03f});
            b.tint=rust*.68f;
            for(float z:{a,d-.032f})b.box(Surface::Steel,{-.076f,0,z},{.076f,h,z+.032f});
            for(float y:{0.f,h-.035f})b.box(Surface::Steel,{-.075f,y,a+.032f},{.075f,y+.035f,d-.032f});
            if(!gutted){
                b.tint=colour;
                b.box(Surface::Signboard,{-.066f,.033f,a+.031f},{.066f,h-.033f,d-.031f});
                if(level)continue;
                for(float s:{-1.f,1.f}){
                    const float x=s*.068f;
                    b.tint=lime*.88f;
                    for(float z:{a+.048f,d-.054f})b.box(Surface::Signboard,{x-.001f,.05f,z},{x+.001f,h-.05f,z+.007f});
                    for(float y:{.054f,h-.063f})b.box(Surface::Signboard,{x-.001f,y,a+.048f},{x+.001f,y+.008f,d-.048f});
                }
            }else{
                b.tint=iron;
                b.rod(Surface::Steel,{0,h-.04f,a+.09f},{0,.04f,d-.086f},.013f,5);
                b.tint=lime*.5f;
                b.rod(Surface::Ceramic,{.012f,.18f,.32f},{.012f,h-.05f,.32f},.016f,7);
                if(level)continue;
                b.tint=colour;
                const V left{.067f,h-.24f,a+.032f},right{.05f,h-.11f,d-.032f};
                b.face(Surface::Signboard,right,left,V(.067f,h-.03f,a+.032f),V(.067f,h-.03f,d-.032f),-Z);
            }
            b.tint=iron*.37f;
            V last{.047f,h-.14f,.036f};
            for(int i=1;i<=9;++i){
                const float t=i/9.f;
                const V next{.047f+.065f*std::sin(3.14159f*t),h-.14f-(.86f+.15f*variant)*t*(1-t),.036f+.11f*t};
                b.rod(Surface::Steel,last,next,.007f,5);
                last=next;
            }
        }
    });
}

// A detail sits on plaster below a real opening. Do not put any extra
// material in the opening itself, even on a window left open by the owner.
uint32_t surround(Library& lib,int mm,int high,int palette,int kind,bool scorched){
    return lib.shape({SillFinish,mm,high,palette,kind,scorched},[&](Builder& b){
        const float w=metres(mm)*.5f,h=metres(high);
        const V body=scorched?V(.063f,.049f,.033f):glaze[palette];
        b.solid=false;
        b.tint=body;
        b.box(Surface::Ceramic,{-w-.052f,-.123f,-.004f},{w+.052f,-.069f,.036f});
        if(kind){
            b.tint=scorched?iron:glm::mix(body,lime,.25f);
            b.box(Surface::Ceramic,{-w-.067f,h+.003f,-.003f},{w+.067f,h+.102f,kind==2?.144f:.041f});
            if(kind==1)for(float side:{-1.f,1.f}){
                const float x=side*(w+.034f);
                b.box(Surface::Ceramic,{x-.03f,0,-.002f},{x+.03f,h+.003f,.024f},Builder::Front|Builder::Left|Builder::Right);
            }
        }
        if(scorched)runoff(b,0,h+.105f,.011f,2*w,-.57f,mm,V(.023f,.019f,.018f));
        for(float x:{-w*.82f,w*.79f})runoff(b,x,-.12f,.006f,std::min(.26f,w*.28f),
            .44f+.073f*palette,kind+(x<0?11:0),scorched?iron:V(.103f,.094f,.061f));
    });
}

// A roof edge picks up the colours of the shop front. Keep the drip
// flashing independent of the parapet beneath it, which remains solid.
uint32_t roofEdge(Library& lib,int mm,int palette,int trim){
    return lib.shape({RoofEdge,mm,palette,trim},[&](Builder& b){
        b.solid=false;
        const float half=metres(mm)*.5f;
        for(int level=0;level<2;++level){
            if(level)b.plainer(.058f);
            b.tint=glaze[palette];
            b.box(Surface::Ceramic,{-half,-.224f,-.006f},{half,-.071f,.043f});
            b.tint=glm::mix(lime,glaze[palette],.38f);
            b.box(Surface::Ceramic,{-half,-.069f,0},{half,.013f,.086f});
            if(level)continue;
            if(trim==1){
                const int bays=std::max(2,int(half*3.9f));
                for(int j=1;j<bays;++j){
                    const float x=half*(2.f*j/bays-1.f);
                    b.tint=lime*.88f;
                    b.box(Surface::Ceramic,{x-.094f,-.316f,0},{x+.094f,-.077f,.066f});
                }
            }else if(trim==2){
                b.tint=lime*.64f;
                b.box(Surface::Ceramic,{-half,-.177f,.041f},{half,-.147f,.066f});
            }
            runoff(b,half*.12f,-.224f,.006f,half*1.4f,.48f,palette,iron);
        }
    });
}

uint32_t aerial(Library& lib,int bearing,bool bent){
    return lib.shape({RoofAerial,bearing,bent},[&](Builder& b){
        b.solid=false;
        const V axis=glm::normalize(V(1.f,.06f*float(2-bearing),.47f*float(bearing-1)));
        const V crossbar=glm::normalize(glm::cross(Y,axis));
        const V foot{0,-.51f,.103f},joint{0,.48f,.103f};
        const V tip=joint+(bent?V(-.59f,.84f,.11f):V(.024f,1.47f,.035f));
        for(int level=0;level<2;++level){
            if(level)b.plainer(.037f);
            b.tint=rust;
            for(float y:{-.466f,-.13f})b.box(Surface::Steel,{-.084f,y,0},{.084f,y+.052f,.136f});
            b.tint={.163f,.174f,.169f};
            b.rod(Surface::Steel,foot,joint,.031f,6);
            b.rod(Surface::Steel,joint,tip,.022f,6);
            b.rod(Surface::Steel,tip-.61f*axis,tip+.72f*axis,.018f,5);
            for(int j=0;j<7;++j){
                if(bent&&(j==1||j==4))continue;
                const auto middle=tip+axis*(j*.21f-.57f);
                const auto arm=crossbar*(.46f-j*.041f);
                b.rod(Surface::Steel,middle-arm,middle+arm-(bent&&j==3?.22f:0.f)*Y,level?.012f:.008f,4);
            }
            if(level)continue;
            b.tint=iron*.34f;
            V last=tip+.14f*axis;
            for(int i=1;i<=14;++i){
                const float u=i/14.f;
                V p=glm::mix(tip+.14f*axis,foot,u)+X*(.116f*std::sin(u*6.28f))+Z*(.118f*std::sin(u*3.14f));
                b.rod(Surface::Steel,last,p,.007f,4);
                last=p;
            }
        }
    });
}

// Cloth left out on the outer drying rail. UV1 identifies the free edge
// to the wind pass. The fold at the top is held by two wooden pegs.
uint32_t rag(Library& lib,int variant,bool torn){
    return lib.shape({OldCloth,variant,torn},[&](Builder& b){
        b.solid=false;
        constexpr V colours[]={{.204f,.274f,.281f},{.37f,.242f,.162f},{.46f,.417f,.295f},{.18f,.195f,.158f}};
        const V dye=colours[variant%4];
        const float height=.49f+.062f*(variant%5);
        for(int level=0;level<2;++level){
            if(level)b.plainer(.027f);
            const int steps=level?6:14;
            for(float side:{1.f,-1.f}){
                const auto patch=[&](int j,int row){
                    const float u=float(j)/steps,v=row*.25f;
                    const float lost=torn?.38f*std::max(0.f,1.f-std::abs(u-.65f)*6.f)+.18f*std::abs(std::sin(23.f*u)):0.f;
                    const float wave=.024f*std::sin(17.f*u+v*.8f)+.009f*std::sin(43.f*u+variant);
                    const float hang=height*(side>0?1.f:.59f)*(1.f-v*v*lost);
                    return V{(u-.5f)*(.5f+.04f*v),.018f-hang*v+.019f*std::sin(7.f*u)*v,
                             side*(.018f+.044f*v*v)+wave*v};
                };
                for(int j=0;j<steps;++j)for(int k=0;k<4;++k){
                    const int a=side>0?j:j+1,c=side>0?j+1:j;
                    const std::array<V,4> p{patch(a,k+1),patch(c,k+1),patch(c,k),patch(a,k)};
                    const V n=glm::normalize(glm::cross(p[2]-p[0],p[3]-p[1]));
                    const V base=dye*(k==3?.71f:1.f);
                    const float down=(k+1)*.25f;
                    const std::array<glm::vec2,4> uv{{{-9,down},{-9,down},{-9,down-.25f},{-9,down-.25f}}};
                    b.soft(Surface::Textile,p,{n,n,n,n},X,{base*.76f,base*.76f,base,base},&uv);
                }
            }
            b.tint=dye;
            b.box(Surface::Textile,{-.25f,.012f,-.018f},{.25f,.018f,.018f},Builder::Top);
            if(!level)for(float x:{-.172f,.177f}){
                b.tint=lime*.58f;
                b.box(Surface::Board,{x-.009f,-.023f,-.027f},{x+.009f,.057f,.027f});
            }
        }
    });
}

uint32_t plinthCourse(Library& lib,int width,int palette,int mark){
    return lib.shape({Skirting,width,palette,mark},[&](Builder& b){
        b.solid=false;
        const float half=.5f*metres(width);
        b.tint=glaze[palette];
        b.box(Surface::Ceramic,{-half,.017f,-.006f},{half,.447f,.021f});
        b.tint=lime*.59f;
        b.box(Surface::Ceramic,{-half,.45f,-.002f},{half,.49f,.047f});
        if(mark>0){
            const float y=.1f*mark;
            b.tint={.17f,.092f,.037f};
            b.stain({V(-half,0,.027f),V(half,0,.027f),V(half,y,.027f),V(-half,y,.027f)},{.09f,.21f,.45f,.50f},X);
        }
        b.tint=iron;
        for(int i=1;i<int(half*4);++i)b.quad(Surface::Ceramic,{i*.5f-half,.017f,.023f},X,Y,.008f,.43f);
        runoff(b,0,.444f,.025f,half*1.96f,.42f,palette,iron);
    });
}

// Chips of glaze and old plaster collected at the sheltered foot of a
// post. The floor is behind it, not on the lower pavement outside.
uint32_t fragments(Library& lib,int palette,int variant){
    return lib.shape({Chips,palette,variant},[&](Builder& b){
        b.solid=false;
        det::Rng dice(det::child(0x581c,variant));
        const auto pick=[&]{return .001f*dice.below(1000);};
        for(int j=0;j<14;++j){
            const float a=6.28f*pick(),r=.014f+.034f*pick();
            const V u=V(std::cos(a),0,std::sin(a))*r,v=glm::cross(u,Y);
            const V p{(pick()-.5f)*.23f,.005f+.004f*pick(),.047f+.28f*pick()};
            b.tint=j%3==0?glaze[palette]:lime*(.43f+.38f*pick());
            b.face(Surface::Ceramic,p-u*.77f,p+v*.64f,p+u+Y*(.007f+.009f*pick()),p-v,glm::normalize(u));
        }
    });
}

uint32_t dampPatch(Library& lib,int width,int variant){
    return lib.shape({Drip,width,variant},[&](Builder& b){
        b.solid=false;
        const float w=metres(width);
        runoff(b,0,0,.004f,w,.87f+.13f*variant,variant,{.121f,.066f,.029f});
        runoff(b,-w*.15f,-.01f,.006f,w*.22f,.94f+.16f*variant,variant+17,{.072f,.048f,.021f});
    });
}

} // namespace

std::optional<BladeSign> frontDetails(Library& lib,const Building& building,std::span<const Fitting> fittings,
                                     const FrontHistory& history,std::vector<Instance>& pieces){
    if(building.empty())return {};
    const int ground=building.ground;
    const bool arcade=building.kind==Kind::Shophouse;
    const auto seed=building.request.building;
    const bool estate=building.kind==Kind::Tower||building.kind==Kind::WalkUp;
    det::Rng family(det::child(estate?building.request.estate:seed,0x786a));
    const int palette=int(family.below(6)),style=int(family.below(3));
    const bool scorched=history.burnt(ground);
    std::optional<BladeSign> panel;
    // Match the clip lines used by assemble(). Walk all four corners in
    // the plot's own frame. No need to retain vertex data on a cache hit.
    const auto fits=[&](V at,glm::vec2 turn,float halfWidth,float back,float front){
        if(!arcade&&building.kind!=Kind::SelfBuilt)return true;
        const auto shared=[&](Side s){return s!=building.front&&!(building.request.plot.streets&bit(s));};
        const auto& plot=building.plot;
        for(float x:{-halfWidth,halfWidth})for(float z:{back,front}){
            const V p=at+rotate(turn,{x,0,z});
            if((shared(Side::Left)&&p.x<metres(plot.x0))||(shared(Side::Right)&&p.x>metres(plot.x1))||
               (shared(Side::Front)&&p.z>-metres(plot.y0))||(shared(Side::Back)&&p.z< -metres(plot.y1)))return false;
        }
        return true;
    };
    const auto add=[&](uint32_t shape,V at,glm::vec2 turn,int floor,float reach){
        pieces.push_back({shape,floor,-1,at,turn,reach});
    };
    const auto plant=[&](V at,glm::vec2 turn,int floor,Growth type,int variant){
        if(!fits(at,turn,type==Growth::Trailing?.75f:.62f,-.02f,.50f))return;
        add(creeper(lib,type,variant),at,turn,floor,type==Growth::Tuft?34.f:62.f);
    };
    const auto parts=components(building);
    const int rise=plinth(building);
    const int tide=int(std::clamp(std::round((history.water-metres(rise))*10.f),0.f,16.f));
    if(building.kind==Kind::SelfBuilt||arcade){
        const auto& floor=building.floors[size_t(ground)];
        uint8_t seen=0;
        for(const auto& c:parts){
            if(c.floor!=ground||(c.part!=Part::Partition&&c.part!=Part::BearingWall))continue;
            const auto& wall=floor.walls[size_t(c.source)];
            if(!floor.facade(wall)||wall.length()<2100||(seen&bit(c.facing)))continue;
            const auto alongWall=[&](const auto& opening){return opening.wall==c.source;};
            if(std::ranges::any_of(floor.windows,alongWall)||std::ranges::any_of(floor.doors,alongWall))continue;
            Fitting face;
            face.facing=c.facing;face.box=c.box;face.bottom=c.bottom;
            const auto turn=direction[int(c.facing)];
            const auto foot=anchor(face);
            const int span=width(face)-220;
            if(!fits(foot,turn,metres(span)*.5f,0,.21f))continue;
            seen|=bit(c.facing);
            add(plinthCourse(lib,span,palette,tide),foot,turn,ground,68.f);
            const auto at=foot+rotate(turn,{.32f*metres(span),0,0});
            add(meterBox(lib,c.top-c.bottom,style,history.searched||scorched,scorched),at,turn,ground,57.f);
            if(!scorched){
                const auto root=foot+rotate(turn,{-.24f*metres(span),-metres(rise),.053f});
                plant(root,turn,ground,Growth::Climbing,int(seed%8));
                plant(root,turn,ground,Growth::Tuft,style);
            }
        }
    }
    bool hasAerial=false;
    if(building.kind!=Kind::Office)for(const auto& c:parts){
        if(c.part!=Part::Parapet||c.facing!=building.front||c.floor<ground)continue;
        Fitting edge;
        edge.facing=c.facing;edge.box=c.box;edge.bottom=c.top;
        const auto turn=direction[int(c.facing)];
        const auto base=anchor(edge);
        const int length=width(edge)-180;
        if(length<1450)continue;
        const float span=metres(length);
        det::Rng dice(det::child(seed,c.box.x1,c.box.y1));
        if(fits(base,turn,span*.5f,-.006f,.09f))
            add(roofEdge(lib,length,palette,style),base,turn,c.floor,168.f);
        if(!estate&&!hasAerial&&length>3300&&dice.chance(3,5)){
            const auto at=base+rotate(turn,{(span*.5f-1.42f)*(dice.chance(1,2)?1.f:-1.f),0,0});
            if(fits(at,turn,1.42f,-.86f,1.1f)){
                add(aerial(lib,int(dice.below(4)),history.battered||history.burnt(c.floor)),at,turn,c.floor,182.f);
                hasAerial=true;
            }
        }
        if(!history.burnt(c.floor)&&length>2170&&dice.chance(1,4))
            plant(base+rotate(turn,{.27f*span,0,.102f}),turn,c.floor,Growth::Trailing,int(dice.below(7)));
    }
    if(arcade){
        const size_t original=pieces.size();
        bool hung=false,meter=false;
        for(size_t k=0;k<original;++k){
            const auto piece=pieces[k];
            if(piece.floor!=ground||size_t(piece.component)>=parts.size())continue;
            const auto& c=parts[size_t(piece.component)];
            if((c.part!=Part::Column&&c.part!=Part::Beam)||c.facing!=building.front)continue;
            const auto turn=direction[int(c.facing)];
            // These are the actual cut-back bounds of shared posts. Collision
            // points survive release of drawing geometry by the stream worker.
            V half{};
            for(const auto& point:lib.shapes()[piece.shape].points)half=glm::max(half,glm::abs(point));
            const bool across=c.facing==Side::Front||c.facing==Side::Back;
            const float w=across?half.x:half.z,d=across?half.z:half.x;
            if(w<.045f||d<.045f)continue;
            const auto place=[&](V local){return piece.position+rotate(turn,local);};
            const auto mm=[](float metres){return int(std::lround(metres*1000));};
            det::Rng dice(det::child(seed,c.box.x0,c.box.y0));
            const int variant=int(dice.below(4));
            if(c.part==Part::Beam){
                if(w<.48f)continue;
                add(cornice(lib,mm(2*w),palette,scorched),place({0,0,d}),turn,ground,105.f);
                if(!scorched&&w>1.14f&&dice.chance(history.searched||tide?3:2,5)){
                    const float centre=(w-1.14f)*(variant%2?1.f:-1.f);
                    add(runner(lib,variant),place({centre,.17f,d+.075f}),turn,ground,65.f);
                }
                continue;
            }
            if(half.y<2.48f)continue;
            add(pier(lib,mm(half.x*2),mm(half.z*2),mm(half.y),palette,tide,variant,scorched),
                piece.position,piece.turn,ground,85.f);
            const auto rear=place({0,0,-d-.02f});
            const auto inward=-turn;
            if(fits(rear,inward,.18f,0,.39f)&&(scorched||variant!=1))
                add(fragments(lib,palette,variant),rear,inward,ground,29.f);
            if(!meter&&d>.132f){
                for(int j:{3,1}){
                    const auto wall=direction[(int(c.facing)+j)%4];
                    const auto socket=piece.position+rotate(wall,{0,0,w});
                    if(!fits(socket,wall,.14f,0,.21f))continue;
                    const bool stripped=scorched||(history.searched&&variant%2==0)||history.battered;
                    add(meterBox(lib,mm(half.y),variant,stripped,scorched),socket,wall,ground,61.f);
                    meter=true;
                    break;
                }
            }
            if(!scorched){
                // At the end of a terrace the stems wind round the free side.
                auto stem=place({0,-metres(rise),d+.036f});
                auto face=turn;
                if(!fits(stem,face,.62f,-.02f,.5f)){
                    for(int j:{1,3}){
                        const auto trial=direction[(int(c.facing)+j)%4];
                        const auto point=piece.position+rotate(trial,{0,0,w+.035f});
                        if(fits(point,trial,.62f,-.02f,.5f)){face=trial;stem=point;break;}
                    }
                }
                if(variant>=2||tide)plant(stem,face,ground,Growth::Climbing,variant+style);
                if(variant!=1)plant(stem,face,ground,Growth::Tuft,variant);
            }
            if(hung||w<.082f||half.y<2.91f)continue;
            const int tall=std::min(1150,mm(half.y-2.36f));
            const float h=metres(tall);
            const V mount=place({0,half.y-h-.082f,d+.035f});
            if(!fits(mount,turn,.12f,-.04f,.69f))continue;
            hung=true;
            const bool gutted=scorched||((history.battered&bit(c.facing))&&dice.chance(2,3));
            const int hue=(palette+variant+1)%6;
            add(bladeBox(lib,hue,tall,gutted,variant),mount,turn,ground,120.f);
            if(gutted)continue;
            BladeSign sign;
            sign.ink={.92f,.807f,.57f};
            for(int side=0;side<2;++side){
                const float s=side==0?1.f:-1.f;
                sign.faces[side]={mount+rotate(turn,{s*.071f,.076f,.384f+s*.19f}),rotate(turn,-Z*s),Y,.38f,h-.152f};
            }
            panel=sign;
        }
    }
    // Limit the small silhouettes to a handful per building. Roll separately
    // for each fitting so losing an awning cannot rearrange every other wall.
    int plants=0,cloths=0;
    for(const Fitting& f:fittings){
        if(f.floor<ground)continue;
        const auto turn=direction[int(f.facing)];
        const auto origin=anchor(f);
        const auto place=[&](V v){return origin+rotate(turn,v);};
        const bool burnt=history.burnt(f.floor);
        const bool low=f.floor<=ground+3;
        const bool storm=(history.battered&bit(f.facing))!=0;
        const int wide=width(f);
        const auto id=det::child(seed,f.box.x0,f.box.y0);
        det::Rng dice(det::child(id,uint64_t(f.floor)*64u+uint64_t(f.type)));
        const int variant=int(dice.below(8));
        if(f.type==Fixture::Sash&&!style::fixed(f.style)&&wide>=560){
            if(f.facing!=building.front&&!low)continue;
            const auto& row=building.floors[size_t(f.floor)];
            if(f.bottom-row.elevation<340)continue;
            if((arcade||burnt||f.facing==building.front||dice.chance(1,3))&&
                fits(origin,turn,metres(wide)*.5f+.08f,-.004f,.15f)){
                add(surround(lib,wide,f.top-f.bottom,palette,style,burnt),origin,turn,f.floor,83.f);
            }
            if(!low||burnt||plants>=3||f.floor<=ground||building.kind==Kind::Office)continue;
            const auto pane=row.windows.at(size_t(f.source)).pane;
            const bool abandoned=history.searched||storm||pane==Pane::Broken||f.wear==wear::Smashed;
            if(!dice.chance(1,abandoned?3:9))continue;
            const float offset=(wide*.0005f-.29f)*(variant%2?1.f:-1.f);
            plant(place({offset,-.043f,.107f}),turn,f.floor,Growth::Trailing,variant);
            ++plants;
        }else if(f.type==Fixture::DryingRack&&f.floor>ground&&!burnt&&wide>900&&cloths<2&&dice.chance(1,history.searched?3:6)){
            const float depth=metres(f.facing==Side::Front||f.facing==Side::Back?f.box.depth():f.box.width());
            const auto rail=place({(variant%2?1.f:-1.f)*(.0005f*wide-.399f),metres(f.top-f.bottom)-.01f,-depth*.03f});
            if(fits(rail,turn,.38f,-.18f,.18f)){
                add(rag(lib,variant,storm||variant==3),rail,turn,f.floor,57.f);
                ++cloths;
            }
        }else if(f.type==Fixture::Downpipe&&f.floor==ground){
            const auto root=place({0,0,-.134f});
            if(fits(root,turn,.22f,0,.01f))add(dampPatch(lib,430,variant%4),root+Y*1.68f,turn,ground,53.f);
            if(!burnt&&plants<5){
                plant(place({0,0,.008f}),turn,ground,Growth::Climbing,variant);
                plant(place({0,0,.012f}),turn,ground,Growth::Tuft,(variant+3)%8);
                ++plants;
            }
        }else if(f.type==Fixture::AirConditioner&&low&&f.wear!=wear::Hung){
            const float depth=metres(f.facing==Side::Front||f.facing==Side::Back?f.box.depth():f.box.width());
            const auto wall=place({0,0,-depth});
            if(fits(wall,turn,.40f,0,.01f))add(dampPatch(lib,std::min(wide,770),variant%4),wall,turn,f.floor,58.f);
        }else if(f.type==Fixture::Awning&&low&&!burnt&&plants<4&&f.wear!=wear::Bare&&dice.chance(1,storm?2:7)){
            plant(place({0,.041f,.006f}),turn,f.floor,Growth::Trailing,variant%4);
            ++plants;
        }
    }
    return panel;
}
} // namespace be::building::kit
