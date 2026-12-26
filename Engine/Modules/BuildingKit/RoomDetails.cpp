#include "Modules/BuildingKit/RoomDetails.hpp"
#include "Modules/BuildingKit/Joinery.hpp"
#include "Core/Deterministic.hpp"
#include <cmath>

namespace be::building::kit {
namespace {
using V = glm::vec3;
constexpr V X{1,0,0}, Y{0,1,0}, Z{0,0,1};
constexpr V page{.65f,.568f,.405f}, ink{.066f,.065f,.053f}, red{.41f,.051f,.024f};
constexpr V dyes[] = {{.045f,.126f,.15f},{.345f,.081f,.046f},{.48f,.295f,.105f},{.09f,.195f,.153f},
                      {.29f,.165f,.188f},{.48f,.407f,.28f},{.055f,.082f,.14f},{.226f,.301f,.25f}};

// Small print, borders and a broken column on the carbon copy. All the
// printing shares the axes of the sheet, including papers on the floor.
void slip(Bench& k,V p,float w,float h,float angle,bool ruled) {
    auto& b=k.b;
    const V a{std::cos(angle),0,std::sin(angle)},u{a.z,0,-a.x};
    p-=(a*w+u*h)*.5f;
    const auto line=[&](V colour,float x,float y,float width,float height) {
        b.tint=colour;
        b.quad(Surface::Cloth,p+a*(x*w)+u*(y*h),a,u,width*w,height*h);
    };
    line(ruled?page:V(.57f,.528f,.425f),0,0,1,1);
    if(k.level)return;
    p.y+=.00065f;
    line(ruled?red:ink,.07f,.82f,.56f,.05f);
    line(ruled?red:ink,.07f,.76f,.86f,.012f);
    for(int row=0;row<6;++row){
        const float y=.145f+.096f*float(row);
        line(ink,.08f,y,.28f+.094f*float((row*7)%4),.016f);
        if(ruled)line(ink,.75f,y,.16f,.016f);
    }
    if(ruled)line(red,.67f,.103f,.009f,.65f);
}

// A little ground-in dirt under the foot. The outer edge falls off softly.
void trace(Bench& k,V p,float radius,float opacity) {
    if(k.level)return;
    auto& b=k.b;
    b.tint={.03f,.016f,.008f};
    V a=X*radius;
    for(int i=1;i<=12;++i){
        const float angle=.523599f*float(i);
        const V z=V(std::cos(angle),0,-std::sin(angle))*radius;
        b.stain({p,p+a,p+z,p},{opacity,0,0,opacity},glm::normalize(a));
        a=z;
    }
}

// A rice bowl, including the foot and the inside of the glaze.
void bowl(Bench& k,V at,bool upsideDown,int colour) {
    const glm::vec2 skin[]={{0,.002f},{.033f,0},{.034f,.009f},{.054f,.021f},{.069f,.044f},
                            {.078f,.068f},{.072f,.068f},{.062f,.042f},{.043f,.022f},{0,.016f}};
    const glm::vec2 rim[]={{.076f,.060f},{.079f,.067f},{.078f,.069f},{.071f,.069f},{.070f,.062f}};
    auto& b=k.b;
    if(upsideDown){
        b.at=at+Y*.069f;
        b.turn=glm::mat3(X,-Y,-Z);
        at={};
    }
    k.turned({Surface::Ceramic,{.89f,.84f,.72f}},at,skin,22);
    if(!k.level)k.turned({Surface::Ceramic,dyes[colour]},at,rim,22);
    b.at={};
    b.turn=glm::mat3(1);
}

// The towel follows the lip instead of meeting a separate vertical panel.
// Warp the hem and the flutes together so the stripes keep their width.
void towel(Bench& k,float x,float depth,int tone) {
    auto& b=k.b;
    const auto corner=[&](float u,int j) {
        const float fold=std::sin(u*17.4f+1.2f);
        const float edge=depth+.018f+.011f*fold;
        const float across=x+u*.272f;
        switch(j) {
        case 0:return V(across-.017f,.755f,depth-.285f+u*.046f);
        case 1:return V(across,.758f+.002f*fold,depth+.003f);
        case 2:return V(across,.743f,edge);
        default:return V(across+.014f,.547f+u*.043f+.008f*fold,edge+.012f);
        }
    };
    const int n=k.level?6:16;
    for(int i=0;i<n;++i){
        const float u=float(i)/float(n),v=float(i+1)/float(n);
        b.tint=(i==1||i==n-2?V(.58f,.495f,.343f):dyes[tone])*(.92f+.08f*std::cos(17.f*u));
        for(int j=0;j<3;++j)
            b.face(Surface::Textile,corner(u,j+1),corner(v,j+1),corner(v,j),corner(u,j),X);
    }
}

void table(Bench& k,float h,float d,TableSetting state,int style) {
    const bool scattered=state==TableSetting::Scattered, packed=state==TableSetting::Cleared;
    const float x=h-.214f, z=d*.5f;
    const V nearRight{x,.754f,z+.101f},left{-x,.754f,z-.016f};
    const int colour=style%2?0:1;
    trace(k,{.12f,.753f,z-.06f},.113f,.61f);
    for(int i=0;i<2;++i)trace(k,{-.1f+.11f*float(i),.753f,z+.12f+.03f*float(i)},.056f,.60f);
    if(packed){
        slip(k,left,.17f,.215f,.12f,true);
        if(style%2)slip(k,nearRight,.095f,.14f,-.34f,false);
        return;
    }
    if(state==TableSetting::Interrupted||(!scattered&&style%3==0)){
        towel(k,-h+.066f,d,style%5);
        trace(k,nearRight-Y*.002f,.096f,.7f);
        bowl(k,nearRight,false,colour);
        const V other=left-Z*.055f;
        trace(k,other-Y*.002f,.096f,.7f);
        bowl(k,other,false,colour);
    } else if(scattered){
        trace(k,nearRight-Y*.002f,.115f,.72f);
        bowl(k,nearRight,true,colour);
        slip(k,left,.215f,.27f,-.2f,true);
        slip(k,left+V(.073f,.003f,.115f),.136f,.18f,.33f,false);
        slip(k,{-x,.005f,d+.077f},.146f,.23f,-.62f,true);
    } else {
        // Some households still had a meal set out. Others had been sorting papers.
        const bool writing=style%3==1;
        if(writing){
            k.board({Surface::Cloth,dyes[style]},left-V(.117f,0,.141f),left+V(.117f,.019f,.141f));
            slip(k,left+Y*.021f,.205f,.253f,-.036f,true);
            slip(k,nearRight,.124f,.18f,-.21f,false);
        } else {
            trace(k,left-Y*.002f,.118f,.69f);
            bowl(k,left,true,colour);
            trace(k,nearRight-Y*.002f,.104f,.67f);
            bowl(k,nearRight,false,colour);
        }
        if(!writing&&style>=4)towel(k,-h+.066f,d,style);
        if(writing)return;
    }
    // Pairs split at the tips when someone has knocked them aside.
    for(int i=0;i<2;++i){
        const float side=float(i);
        const V a{x-.113f+side*.014f,.759f,z+.25f};
        const V b{x-.164f+side*(scattered?.073f:.023f),.759f,z+.021f};
        k.rod({Surface::Board,{.31f,.154f,.051f}},a,b,.0039f,6);
        k.rod({Surface::Board,red},a,glm::mix(a,b,.24f),.0045f,6);
    }
}

void desk(Bench& k,float h,float d,TableSetting state,int style) {
    const V edge{h-.176f,.752f,d-.145f};
    const bool mess=state==TableSetting::Scattered;
    slip(k,edge,.189f,.204f,mess?.35f:-.075f,true);
    if(state==TableSetting::Cleared)return;
    if(mess){
        slip(k,edge+V(-.066f,.002f,.042f),.14f,.155f,-.42f,false);
        slip(k,{h-.17f,.005f,d+.12f},.185f,.23f,-.42f,false);
    }
    const V p{.113f,.75f,.117f};
    trace(k,p+Y*.002f,.069f,.62f);
    const glm::vec2 pot[]={{.036f,0},{.04f,.106f},{.036f,.106f},{.032f,.008f},{0,.008f}};
    k.turned({Surface::Board,dyes[style]},p,pot,14);
    for(int i=0;i<5;++i){
        const V end=p+V(.024f*float(i-2),.147f+.013f*float((i*3)%4),i%2?.029f:-.021f);
        k.rod({Surface::Board,dyes[(style+i)%8]},p+Y*.029f,end,.005f,6);
    }
    k.rod({Surface::Board,dyes[1]},edge+V(-.055f,.007f,.057f),edge+V(.078f,.007f,-.016f),.005f,6);
}

// An open ledger with a dark binding and carbon copies. Stay to the
// right of the calculator. On glass cases there is no till to dress.
void counter(Bench& k,float h,int look,TableSetting state,int style) {
    const float top=look==0?.955f:look==1?.92f:1.f;
    const V p{h-.31f,top,.333f};
    const bool tossed=state==TableSetting::Scattered;
    if(state!=TableSetting::Cleared){
        k.board({Surface::Cloth,dyes[style]},p-V(.19f,0,.127f),p+V(.19f,.006f,.127f));
        for(float side:{-1.f,1.f}){
            const V centre=p+X*(side*.093f);
            const float thick=side>0?.023f:.014f;
            k.board({Surface::Cloth,page*.79f},centre-V(.088f,-.006f,.122f),centre+V(.088f,thick,.122f));
            slip(k,centre+Y*(thick+.001f),.176f,.243f,0,true);
        }
        k.rod({Surface::Board,dyes[6]},p+V(.018f,.03f,.112f),p+V(.115f,.03f,.021f),.005f,7);
    }
    slip(k,{-.085f,top+.003f,.331f},.102f,.176f,-.19f,true);
    slip(k,{-.053f,top+.005f,.385f},.085f,.142f,.32f,false);
    if(tossed){
        slip(k,{-.12f,.005f,.81f},.124f,.212f,-.66f,true);
        slip(k,{.16f,.005f,.746f},.098f,.18f,.19f,false);
    }
    if(!look)return;
    const V till{-h+.12f,top+.1f,.08f};
    k.board({Surface::Board,{.013f,.026f,.024f}},till+V(.094f,.027f,.051f),till+V(.284f,.119f,.057f));
    k.board({Surface::Board,ink},till+V(.032f,0,.089f),till+V(.264f,.009f,.316f));
    if(!k.level){
        for(int i=0;i<5;++i)for(int j=0;j<5;++j){
            const V low=till+V(.037f+.045f*float(i),.009f,.094f+.044f*float(j));
            k.board({Surface::Board,i==4?red:i<3?page*.74f:dyes[7]},low,low+V(.038f,.009f,.037f));
        }
        for(int j=0;j<4;++j)
            k.board({Surface::Board,ink},{.066f,top+.018f,.317f+float(j)*.032f},{.156f,top+.022f,.339f+float(j)*.032f});
    }
    // The last receipt curls back over the empty printer.
    k.board({Surface::Board,ink},till+V(.276f,0,.102f),till+V(.358f,.03f,.272f));
    k.b.tint=page;
    V a=till+V(.284f,.031f,.198f);
    for(const V step:{V(0,.054f,-.009f),V(0,.014f,.024f),V(0,-.009f,.036f),V(0,-.076f,.061f)}){
        const V z=a+step,w=X*.066f;
        k.b.face(Surface::Cloth,a,a+w,z+w,z,X);
        k.b.face(Surface::Cloth,z,z+w,a+w,a,X);
        a=z;
    }
}

void crate(Bench& k,V p,int tone) {
    // Empty display tray with low sides, once full of small boxes.
    const Stuff board{Surface::Board,dyes[tone]};
    k.board(carton,p,p+V(.32f,.012f,.225f));
    for(float x:{0.f,.311f})k.board(carton,p+X*x,p+V(x+.009f,.135f,.222f));
    k.board(carton,p,p+V(.32f,.176f,.009f));
    k.board(board,p+Z*.219f,p+V(.32f,.064f,.229f));
    k.board({Surface::Cloth,page},p+V(.161f,.016f,.229f),p+V(.293f,.05f,.231f),Builder::Front);
}

// Only the highest shelf holds a display. Lower boards are left for
// searchable goods. The price labels hang outside their front edge.
void shelf(Bench& k,float h,float d,bool steelRack,TableSetting state,int style,Display trade) {
    const float top=steelRack?1.775f:1.592f,front=steelRack?d-.002f:d-.054f;
    const bool bare=state==TableSetting::Cleared||state==TableSetting::Scattered;
    for(int row=0;row<(steelRack?3:4);++row){
        const float y=steelRack?.678f+float(row)*.54f:row==3?1.58f:.52f+float(row)*.36f;
        for(int col=0;col<4;++col){
            const int code=style+row*7+col*3;
            if(code%5<2||((style+col+row*2)%7==0))continue;
            const V p{h*(float(col)*.49f-.819f)+.007f*float(code%9),y-.033f,front+.003f};
            k.b.tint=code%4?page:V(.68f,.31f,.063f);
            k.b.quad(Surface::Cloth,p,X,Y,.129f,.048f);
            if(k.level)continue;
            k.b.tint=red;
            k.b.quad(Surface::Cloth,p+V(.006f,.005f,.0009f),X,Y,.03f,.038f);
            k.b.tint=ink;
            for(int i=0;i<3;++i)
                k.b.quad(Surface::Cloth,p+V(.045f,.009f+.012f*float(i),.0009f),X,Y,.04f+.01f*float((code+i)%4),.005f);
        }
    }
    const float x=steelRack?h-.479f:style%2?h-.526f:-h+.087f;
    const V p{x,top,.067f};
    if(!steelRack&&!bare&&style%3!=2)crate(k,{style%2?-h+.07f:h-.42f,top,.062f},(style+2)%8);
    switch(trade){
    case Display::Fabric:{
        // A few bolts, their selvage bands and the hollow cardboard cores.
        if(steelRack&&style%2==0){
            // Samples stacked end-on with a worn band round the bundle.
            for(int i=0;i<(bare?2:4);++i){
                const V a=p+V(.011f*float(i%3),.047f*float(i),.01f*float(i%2));
                k.pad({Surface::Textile,dyes[(style+i)%8]},a,a+V(.29f,.048f,.243f),.016f);
                k.board({Surface::Cloth,page},a+V(.152f,.003f,.242f),a+V(.19f,.046f,.244f),Builder::Front);
            }
            break;
        }
        for(int i=0;i<(bare?1:steelRack?2:style%3==0?4:5);++i){
            const int j=i<3?i:i-3;
            const V a=p+V(.071f+.123f*float(j)+(i<3?0.f:.062f),i<3?.061f:.167f,.002f*float(i));
            const V end=a+Z*(.25f-.018f*float(i%3));
            k.rod({Surface::Textile,dyes[(style+i)%8]},a,end,.061f,18);
            if(k.level)continue;
            k.rod({Surface::Cloth,page},end-Z*.052f,end-Z*.034f,.062f,18,false);
            k.rod(carton,end,end+Z*.006f,.024f,12);
            k.rod({Surface::Board,ink},end+Z*.006f,end+Z*.007f,.016f,12);
        }
        break;
    }
    case Display::Food:
        for(int i=0;i<(bare?1:3);++i)for(int j=0;j<1+(style+i)%3;++j)
            bowl(k,p+V(.06f+.161f*float(i),.019f*float(j),.115f),false,i%2);
        break;
    case Display::Print:
        for(int i=0;i<(bare?2:7);++i){
            const V a=p+V(.01f*float(i%3),float(i)*.031f,.009f*float(i%4));
            k.board({Surface::Cloth,dyes[(style+i)%8]},a,a+V(.293f,.031f,.2f));
            k.board({Surface::Cloth,page},a+V(.035f,.004f,.2f),a+V(.122f,.028f,.202f),Builder::Front);
        }
        break;
    case Display::Pharmacy:
        for(int i=0;i<(bare?1:4);++i){
            const V a=p+V(.102f*float(i),0,.06f+.017f*float(i%3));
            k.board({Surface::Cloth,page},a,a+V(.092f,.159f,.115f));
            k.board({Surface::Cloth,dyes[0]},a+V(0,.02f,.115f),a+V(.092f,.061f,.117f),Builder::Front);
            for(const auto size:{V(.013f,.047f,0),V(.047f,.013f,0)}){
                const auto c=a+V(.046f,.108f,.118f);
                k.board({Surface::Board,red},c-size*.5f,c+size*.5f+Z*.001f,Builder::Front);
            }
        }
        break;
    case Display::Repairs:
        for(int i=0;i<(bare?1:3);++i){
            const V a=p+V(.07f+.136f*float(i),0,.138f);
            k.rod({Surface::Board,dyes[(style+i)%8]},a,a+Y*.17f,.052f,14);
            for(float y:{.009f,.156f})k.rod(carton,a+Y*y,a+Y*(y+.014f),.067f,14);
            k.rod({Surface::Board,ink},a+Y*.17f,a+Y*.172f,.019f,10);
        }
        break;
    default: crate(k,p,style); break;
    }
    if(bare)slip(k,{-.185f,.005f,d+.117f},.138f,.226f,.37f,false);
}
} // namespace

std::optional<uint32_t> roomDetail(Library& library,const FurnitureMake& m,TableSetting state,Display trade) {
    using enum FurnitureType;
    if(m.type!=Table&&m.type!=Desk&&m.type!=Counter&&m.type!=Shelf)return {};
    if((m.type==Counter||m.type==Shelf)&&m.room!=RoomType::Shop)return {};
    if(m.type!=Shelf)trade=Display::General;
    Workshop s(library,m,3,4);
    const int style=int(det::child(m.seed,0x7253)%8);
    const int look=m.type==Counter?s.look:m.type==Shelf?s.look%2:0;
    const float h=s.w*.5f,d=s.d;
    return cut(library,{192,int(m.type),m.width,m.depth,int(state),int(trade),look,style},[&](Bench& k){
        switch(m.type){
        case Table: table(k,h,d,state,style); break;
        case Desk: desk(k,h,d,state,style); break;
        case Counter: counter(k,h,look,state,style); break;
        case Shelf: shelf(k,h,d,look==0,state,style,trade); break;
        default: break;
        }
    });
}
} // namespace be::building::kit
