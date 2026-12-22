#include "Modules/Character/Motor.hpp"
#include <cmath>
#include <cstdio>
#include <vector>
using namespace be::character;
namespace {
int failed=0;
void check(bool success,const char* name,float value=0){
    std::printf("%s  %s (%.4f)\n",success?"PASS":"FAIL",name,double(value));
    failed+=!success;
}
const Box ground{{0,-.1f,0},{30,.1f,30}};
Box block(glm::vec3 low,glm::vec3 high){return {(low+high)*.5f,(high-low)*.5f};}
// A wall across the way at 1 m, .24 m thick, with a window of this width and sill.
std::vector<Box> window(float width,float sill,float head=2.4f){
    const float a=-1.24f,b=-1.f;
    return {ground,block({-4,0,a},{-.5f*width,3,b}),block({.5f*width,0,a},{4,3,b}),
            block({-.5f*width,0,a},{.5f*width,sill,b}),block({-.5f*width,head,a},{.5f*width,3,b})};
}
std::optional<Vault> over(const std::vector<Box>& level,float speed=0,glm::vec3 feet={0,0,-.3f},float heading=0,VaultLimits limits={}){
    Motor m;
    m.load(1,level);m.reset(feet,heading);
    return findVault(m,feet,heading,speed,1,limits);
}
// The body is above everything between the edges and comes down behind it.
bool sound(const Vault& v,float top){
    float peak=-1,jump=0;
    glm::vec3 last=v.at(0);
    for(float t=0;t<=v.seconds();t+=1.f/120){
        const auto at=v.at(t);
        if(v.over(t)>.02f&&v.over(t)<.98f&&at.y<top)return false;
        peak=std::max(peak,at.y);jump=std::max(jump,glm::distance(at,last));last=at;
    }
    return peak<top+.12f&&jump<.06f;
}
}
int main(){
    auto v=over(window(1.2f,.9f));
    check(v&&sound(*v,.9f)&&std::abs(v->height-.9f)<.02f,"a window from standing",v?v->seconds():0);
    check(v&&v->at(v->seconds()).z<-1.5f&&v->at(v->seconds()).y<.05f&&!v->falls,"to the ground behind",v?v->at(v->seconds()).z:0);
    const auto run=over(window(1.2f,.9f),4.2f,{0,0,.3f});
    check(run&&run->running&&sound(*run,.9f)&&v&&run->seconds()<v->seconds(),"faster at a run",run?run->seconds():0);
    VaultLimits slow;slow.slowness=1.8f;
    const auto stiff=over(window(1.2f,.9f),0,{0,0,-.3f},0,slow);
    check(stiff&&v&&stiff->seconds()>1.7f*v->seconds(),"slower for the stiff",stiff?stiff->seconds():0);
    check(bool(over(window(1.2f,.9f),0,{.42f,0,-.3f})),"beside the middle of the window");
    check(!over(window(.45f,.9f)),"not through a narrow one");
    check(!over(window(1.2f,.9f,1.8f)),"nor a low one");
    check(!over(window(1.2f,1.5f)),"nor over a high sill");
    VaultLimits strong;strong.pull=1.8f;
    const auto up=over(window(1.2f,1.65f,2.9f),0,{0,0,-.3f},0,strong);
    check(up&&!up->running&&sound(*up,1.65f)&&up->seconds()>1.5f,"unless somebody pulls up to it",up?up->seconds():0);
    auto canopy=window(1.2f,.9f);
    canopy.push_back(block({-3,.8f,-2.f},{3,.9f,-1.24f}));
    const auto ledge=over(canopy);
    check(ledge&&!ledge->falls&&std::abs(ledge->at(ledge->seconds()).y-.9f)<.03f&&ledge->at(ledge->seconds()).z<-1.5f,"out onto a ledge",ledge?ledge->at(ledge->seconds()).y:0);
    const auto skew=over(window(2.4f,.9f),0,{0,0,-.4f},.4f);
    check(skew&&std::abs(skew->heading)<.06f,"straight over, come at an angle",skew?skew->heading:9);
    const auto rail=over({ground,block({-3,.98f,-1.05f},{3,1.04f,-1.f})});
    check(rail&&sound(*rail,1.04f),"a railing with nothing under the bar",rail?rail->seconds():0);
    const auto table=over({ground,block({-.8f,.71f,-1.8f},{.8f,.75f,-1.f})});
    check(table&&sound(*table,.75f),"a table",table?table->beyond.z:0);
    check(!over({ground,block({-3,0,-4},{3,.9f,-1.f})}),"no platform, which is climbed");
    check(!over({ground,block({-3,0,-1.24f},{3,.9f,-1.f}),block({-3,0,-3},{3,3,-1.5f})}),"no wall right behind");
    // From a floor above the street.
    const auto high=[&](float below,VaultLimits limits={}){
        auto level=window(1.2f,.9f);
        level[0]=block({-30,-.2f,-1.24f},{30,0,30});
        level.push_back(block({-30,-below-.2f,-30},{30,-below,-1.24f}));
        return over(level,0,{0,0,-.3f},0,limits);
    };
    const auto down=high(1.6f);
    check(down&&down->falls&&std::abs(down->drop-2.5f)<.03f,"a jump down to lower ground",down?down->drop:0);
    check(!high(3.3f),"never out of the first floor");
    VaultLimits bold;bold.fall=40;bold.leap=8;
    const auto far=high(10,bold);
    check(far&&far->falls&&std::abs(far->drop-10.9f)<.05f&&far->at(far->seconds()).y>0,"unless that is allowed",far?far->drop:0);
    check(!high(60,bold),"nor where no ground is in reach");
    const auto roof=[&](float below,float speed){
        const std::vector<Box> level{block({-30,-.2f,-1.24f},{30,0,30}),block({-3,0,-1.24f},{3,.9f,-1.f}),block({-30,-below-.2f,-30},{30,-below,-1.24f})};
        return over(level,speed,{0,0,speed>0?.3f:-.3f},0,bold);
    };
    check(bool(roof(6,0)),"over a parapet down one floor");
    check(!roof(6,4.2f)&&!roof(10,0),"but not at a run, nor from high up");
    // The bodies themselves.
    const auto cross=[&](const std::vector<Box>& level,glm::vec2 stick,bool sprint,glm::vec3 from,float& longest){
        Motor m;
        m.load(1,level);m.reset(from);
        Drive d;d.movement=stick;d.sprint=sprint;
        bool passed=false;
        float leap=0,time=0;
        for(int i=0;i<240;++i){
            const auto before=m.state().feet;
            d.jump=i==(sprint?50:20);
            if(sprint&&m.state().feet.z<.75f&&!passed&&!m.state().climbing)d.jump=true;
            m.update(1./60,d);
            if(m.state().vaulting){passed=true;time+=1.f/60;d.movement={};}
            leap=std::max(leap,glm::distance(m.state().feet,before));
        }
        longest=leap;
        return passed?m.state():Motion{};
    };
    float leap=0;
    const auto still=cross(window(1.2f,.9f),{},false,{0,0,-.4f},leap);
    check(still.feet.z<-1.45f&&still.feet.y<.02f&&still.grounded&&!still.crouched&&!still.climbing&&leap<.1f,"goes through a window from standing",still.feet.z);
    const auto quick=cross(window(1.2f,.9f),{0,1},true,{0,0,5},leap);
    check(quick.feet.z<-1.6f&&quick.grounded&&!quick.climbing&&leap<.13f,"and at a sprint",leap);
    const auto fell=cross([&]{auto l=window(1.2f,.9f);l[0]=block({-30,-.2f,-1.24f},{30,0,30});l.push_back(block({-30,-1.8f,-30},{30,-1.6f,-1.24f}));return l;}(),{},false,{0,0,-.4f},leap);
    check(std::abs(fell.feet.y+1.6f)<.03f&&fell.grounded,"and down to lower ground",fell.feet.y);
    {
        Motor m;
        m.load(1,window(1.2f,.9f));m.reset({6,0,6});
        const int id=m.addAgent({0,0,-.35f});
        for(int i=0;i<10;++i)m.moveAgent(id,1./60,{},0);
        const auto way=findVault(m,m.agent(id).feet,0,0,1,slow);
        const bool set=way&&m.vaultAgent(id,*way);
        int frames=0;
        for(;frames<400&&(m.agent(id).vaulting||frames==0);++frames)m.moveAgent(id,1./60,{},0);
        for(int i=0;i<30;++i)m.moveAgent(id,1./60,{},0);
        check(set&&m.agent(id).feet.z<-1.45f&&m.agent(id).grounded&&frames>150,"an agent goes the same way, slowly",float(frames)/60);
    }
    return failed!=0;
}
