#include "Modules/Character/OrbitCamera.hpp"
#include <algorithm>
#include <cmath>
namespace be::character {
namespace {
constexpr float Radius=.135f;
// Boxes, chairs and what is being carried do not push the camera: only what is larger, in metres.
constexpr float Small=1;
// How much of the way is free.
float reach(const Motor& world,glm::vec3 from,glm::vec3 way,float r=Radius){return world.sweep(from,from+way,r,Small).fraction;}
// As far as it is free, but for a finger's breadth, so that the next sweep does not start in the wall.
glm::vec3 along(const Motor& world,glm::vec3 from,glm::vec3 way){
    const float whole=glm::length(way);
    if(whole<1e-4f)return from;
    const float f=reach(world,from,way);
    return from+way*(f<1?std::max(0.f,f-.02f/whole):1.f);
}
// Bars, a post or the edge of a frame leave most of the character in sight. How
// many of seven lines from the head pass, or none when the eye would touch something.
// Two at least for a narrow thing right before the eye, with free sight beside it.
int sight(const Motor& world,glm::vec3 from,glm::vec3 eye,glm::vec3 right){
    if(world.sweep(eye,eye+glm::vec3(0,.02f,0),Radius,Small).fraction<1)return 0;
    int seen=0;
    for(const glm::vec2 o:{glm::vec2(0,0),glm::vec2(.17f,0),glm::vec2(-.17f,0),glm::vec2(0,.15f),glm::vec2(0,-.25f),glm::vec2(.09f,-.1f),glm::vec2(-.09f,-.1f)}){
        const auto at=from+right*o.x+glm::vec3(0,o.y,0);
        seen+=world.sweep(at,eye,.012f,Small).fraction>=1;
    }
    if(seen<2&&world.sweep(from,eye+right*.32f,.012f,Small).fraction>=1&&world.sweep(from,eye-right*.32f,.012f,Small).fraction>=1)seen=2;
    return seen;
}
}
glm::vec3 OrbitCamera::forward() const {
    return {std::sin(yaw)*std::cos(pitch),std::sin(pitch),-std::cos(yaw)*std::cos(pitch)};
}
void OrbitCamera::update(const Motor& world,glm::vec2 radians,float dt,bool cut) {
    const auto& p=world.state();
    yaw=std::remainder(yaw+radians.x,6.2831853f);
    pitch=std::clamp(pitch+radians.y,-1.17f,1.04f);
    const bool snap=cut||!ready;
    ready=true;
    const auto damp=[&](float a,float b,float k){return snap?b:b+(a-b)*std::exp(-k*dt);};
    closeness=damp(closeness,std::clamp(aim,0.f,1.f),10.f);
    guarded=damp(guarded,std::clamp(armed,0.f,1.f),7.f);
    const float level=p.feet.y+(framing.height+framing.guard*guarded-.61f*p.stance)*stature;
    height=std::clamp(damp(height,level,p.grounded?15.f:25.f),level-.18f,level+.14f);
    glm::vec3 center{p.feet.x,height,p.feet.z};
    if(framing.close>0){steady(world,center,dt,snap);return;}
    shoulder=damp(shoulder,side,12.f);
    const glm::vec3 offset=glm::vec3(std::cos(yaw),0,std::sin(yaw))*((framing.shoulder+framing.guardShoulder*guarded+.1f*closeness)*shoulder);
    const float size=.4f+.6f*stature,desired=(framing.distance-framing.crouched*p.stance)*size*(1.f-.5f*closeness);
    const glm::vec3 back=-forward();
    glm::vec3 anchor;
    float limit;
    const auto place=[&]{
        anchor=center+offset*reach(world,center,offset);
        limit=desired*reach(world,anchor,back*desired);
    };
    place();
    if(framing.lift>0){
        // Told from the usual height, or what is seen from higher up would bring the view down again.
        lifted=damp(lifted,1.f-glm::smoothstep(.95f,1.3f,limit/size),7.f);
        if(lifted>.001f){
            const glm::vec3 up{0,framing.lift*stature*lifted,0};
            center+=up*reach(world,center,up);
            place();
        }
    }
    boom=std::min(limit,damp(boom,limit,6.3f));
    // Clip the diagonal too when a corner lies between the shoulder and the spine.
    const auto delta=anchor+back*boom-center;
    eye=center+delta*reach(world,center,delta);
}
void OrbitCamera::steady(const Motor& world,glm::vec3 center,float dt,bool snap){
    const auto& p=world.state();
    const auto ease=[&](float a,float b,float k){return snap?b:b+(a-b)*std::exp(-k*dt);};
    const bool told=hint&&!hint->open,sky=hint&&hint->open; // In a room, or out of doors, by what the level knows.
    raised=ease(raised,((told?hint->raise:0.f)+(within==Space::Open?0.f:framing.lift))*stature,4.f);
    wary=ease(wary,embattled?1.f:0.f,3.f);
    if(std::abs(raised)>.001f)center=along(world,center,{0,raised,0});
    const auto near=[&](glm::vec3 a){return glm::length(glm::vec2(a.x-p.feet.x,a.z-p.feet.z))+std::abs(a.y-p.feet.y);};
    const auto damp=[&](float a,float b,float k){return snap?b:b+(a-b)*std::exp(-k*dt);};

    // What kind of space this is, measured all round and not where the view points, so
    // that looking about does not change it. A few directions each time.
    constexpr float Far=3.2f;
    const auto measure=[&](unsigned k){
        if(k==8){ceiling=2.6f*reach(world,center,{0,2.6f,0},.1f);return;}
        const float a=float(k)*.7853982f;
        walls[k]=Far*reach(world,center,Far*glm::vec3(std::sin(a),0,-std::cos(a)),.1f);
    };
    if(snap)for(unsigned k=0;k<9;++k)measure(k);
    else for(int n=0;n<3;++n){measure(turnOf);turnOf=(turnOf+1)%9;}
    int around=0;
    float width=2*Far;
    for(size_t k=0;k<8;++k){around+=walls[k]<Far-.2f;if(k<4)width=std::min(width,walls[k]+walls[k+4]);}
    const bool roof=ceiling<2.5f;
    // An awning over a pavement has one wall, a room has them on most sides.
    const bool passage=framing.snug>0&&width<1.95f,wide=framing.snug<=0||width>2.4f;
    const bool room=sky?passage&&around>=6&&!roof:roof?around>=4:around>=6,outside=sky?!room&&wide:roof?around==0:around<=4;
    if(told){within=Space::Room;opening=narrowing=widening=leaving=0;enclosed=tight=p.feet;indoors=true;}
    else if(sky&&indoors&&!snap){
        within=Space::Open;opening=narrowing=widening=0;enclosed=tight=p.feet;
        indoors=false;leaving=2.5f;
    }else if(indoors=false;snap){
        within=!room?Space::Open:passage?Space::Passage:Space::Room;
        opening=narrowing=widening=0;enclosed=tight=p.feet;
    }else if(within==Space::Open){
        narrowing=room&&leaving<=0?narrowing+dt:0;
        if(narrowing>(sky?.35f:.2f)){within=passage?Space::Passage:Space::Room;opening=narrowing=widening=0;enclosed=tight=p.feet;}
    }else{
        // Out again only well away from where it was last narrow, so that a step or two
        // at a door changes nothing.
        if(!outside){opening=0;enclosed=p.feet;}else if(!embattled)opening+=dt;
        if(opening>framing.wait&&(near(enclosed)>(sky?.6f:2.2f)||(opening>2&&around==0&&!roof))){within=Space::Open;opening=narrowing=widening=0;}
        else if(within==Space::Room){
            narrowing=passage?narrowing+dt:0;
            if(narrowing>.35f){within=Space::Passage;narrowing=widening=0;tight=p.feet;}
        }else{
            if(!wide){widening=0;tight=p.feet;}else widening+=dt;
            if(widening>framing.wait&&near(tight)>1.f){within=Space::Room;narrowing=widening=0;}
        }
    }

    // A little behind the character, whose weight then shows when it sets off and stops.
    const glm::vec2 feet{p.feet.x,p.feet.z};
    if(snap||glm::distance(trail,feet)>1.5f){trail=feet;trailSpeed={};}
    const float lag=framing.lag*(1.f-.85f*closeness)*(within==Space::Open?1.f:.5f);
    if(lag<=0)trail=feet;
    else{
        const float w=2.f/lag,e=std::exp(-w*dt);
        const auto off=trail-feet,pull=trailSpeed+off*w;
        trail=feet+(off+pull*dt)*e;trailSpeed=(trailSpeed-pull*w*dt)*e;
    }
    const glm::vec3 behind{trail.x-feet.x,0,trail.y-feet.y};
    const auto base=along(world,center,behind);

    // Over the other shoulder while this one is in a wall. The player's choice comes back.
    const bool open=within==Space::Open;
    const float aside=(open?framing.shoulder:told?hint->shoulder:framing.closeShoulder)+framing.guardShoulder*guarded+.1f*closeness;
    const glm::vec3 right{std::cos(yaw),0,std::sin(yaw)};
    const auto lane=[&](float s){return reach(world,base,right*(s*(aside+.05f)));};
    const float chosen=lane(side);
    if(!dodging){
        cramped=chosen<.6f&&lane(-side)>=1?cramped+dt:0;
        if(cramped>.3f){dodging=true;roomy=0;}
    }else{
        roomy=chosen>=1?roomy+dt:0;
        if(roomy>1.5f*framing.wait||(chosen>.6f&&lane(-side)<.6f)){dodging=false;cramped=0;}
    }
    const float size=.4f+.6f*stature;
    const float rest=open?(framing.distance-framing.crouched*p.stance)*(1.f-.5f*closeness)+framing.rush*glm::smoothstep(3.6f,4.7f,p.speed)
                         :((told?hint->distance:within==Space::Passage?std::lerp(framing.snug,framing.close,wary):framing.close)+framing.fight*wary)*(1.f-.15f*closeness);
    const float goal=rest*size;
    const auto backAt=[&](float turn){
        return -glm::vec3(std::sin(yaw+turn)*std::cos(pitch),std::sin(pitch),-std::cos(yaw+turn)*std::cos(pitch));
    };
    // Now, and where the view and the character will be in a moment.
    if(!snap&&dt>0)spin+=(std::remainder(yaw-lastYaw,6.2831853f)/dt-spin)*(1.f-std::exp(-dt*20.f));
    else spin=0;
    lastYaw=yaw;
    const float turn=std::clamp(spin*.2f,-.7f,.7f);
    // Closer behind the head where the shoulder would be in the way, rather than nearer:
    // the greatest share of the offset that leaves the whole distance, now and in a
    // moment. Where none does, as with the back to a wall, it stays as it is.
    shoulder=damp(shoulder,dodging?-side:side,open?12.f:7.f);
    for(float s:{1.f,.6f,.3f,0.f}){
        const auto clear=[&](float t){
            const auto off=glm::vec3(std::cos(yaw+t),0,std::sin(yaw+t))*(aside*shoulder*s);
            return reach(world,base,off)>=1&&reach(world,base+off,backAt(t)*goal)>=1;
        };
        if(clear(0)&&(std::abs(turn)<.05f||clear(turn))){share=snap?s:share+(s-share)*(1.f-std::exp(-(s<share?14.f:4.f)*dt));break;}
        if(snap)share=0;
    }
    lateral=damp(lateral,aside*shoulder*share,14.f);
    const auto anchor=along(world,base,right*lateral);
    // Up to where the view still is, for when it is on its way to a nearer place.
    const float span=std::max(goal,boom);
    float limit=span*reach(world,anchor,backAt(0)*span);
    // Bars and posts may be in the way for a moment.
    if(limit<goal-.01f&&!snap){
        const int seen=sight(world,center,anchor+backAt(0)*std::max(boom,limit),right);
        veiled=seen>=5?std::max(0.f,veiled-dt):seen>=2?veiled+dt:1.f;
        if(veiled<.35f)limit=std::max(limit,std::min(boom,goal));
    }else veiled=0;
    const glm::vec3 going=glm::vec3(p.velocity.x,0,p.velocity.z)*.22f;
    const auto then=along(world,anchor,going);
    float soon=veiled>0&&veiled<.35f?limit:goal*reach(world,then,backAt(turn)*goal);
    if(soon<goal-.01f&&soon<limit&&sight(world,then,then+backAt(turn)*goal,{std::cos(yaw+turn),0,std::sin(yaw+turn)})>=2)soon=goal;
    if(want>=asked-.005f)want=goal; // Another distance is asked for, and nothing held the view.
    asked=goal;
    if(snap)leaving=0;
    if(snap){want=std::min(goal,limit);free=0;blocked=p.feet;}
    else if(leaving>0){
        // Through the door behind the character as soon as it lets the view pass.
        want=std::max(std::min(limit,std::max(soon,boom)),std::min(.55f*size,goal));free=0;blocked=p.feet;
        leaving=want>=goal-.005f&&boom>.97f*goal?0.f:leaving-dt;
    }
    else if(std::min(limit,soon)<std::min(want,goal)-.005f&&want>std::min(.55f*size,goal)+.001f){
        // Not held any nearer than this. Closer to a wall it goes in and out with it.
        want=std::max(std::min(limit,soon),std::min(.55f*size,goal));free=0;blocked=p.feet;
    }else if(want<goal-.005f){
        if(limit<want){free=0;blocked=p.feet;}
        // Back to what there is space for all round in a room, so that turning finds no wall.
        // In the open to either side of where the view points.
        float space=std::min(limit,soon);
        if(open)for(float a:{-.6f,.6f})space=std::min(space,goal*reach(world,anchor,backAt(a)*goal));
        else for(float w:walls)space=std::min(space,w-.04f);
        space=std::min(space,goal);
        const bool more=space>std::min(want+.1f*size,goal-.02f);
        spare=free>0&&more?std::min(spare,space):space;
        free=more?free+dt:0;
        if(free>framing.wait*(embattled?2.f:1.f)&&(near(blocked)>.8f||free>3.f)){want=spare;free=0;}
    }
    // Quick on the way in, slow on the way out, and never a jump but to stay out of a wall.
    const float to=std::min(want,goal),half=to<boom?(to<limit-.3f&&limit>=goal-.01f?.16f:.06f):leaving>0?.19f:.3f;
    if(snap){boom=to;speed=0;}
    else{
        const float w=1.678f/half,e=std::exp(-w*dt),off=boom-to,pull=speed+off*w;
        const float next=to+(off+pull*dt)*e;
        speed=(speed-pull*w*dt)*e;
        const float most=leaving>0?6.f:1.6f;
        boom=std::clamp(next,boom-2.6f*dt,boom+most*dt);
        if(boom!=next)speed=std::clamp(speed,-2.6f,most);
    }
    if(boom>limit){boom=limit;speed=std::min(speed,0.f);}
    const auto delta=anchor+backAt(0)*boom-center;
    const float whole=reach(world,center,delta);
    eye=center+delta*(whole<1&&!snap&&veiled<.35f&&sight(world,center,center+delta,right)>=2?1.f:whole);
}
}
