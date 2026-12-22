#include "Modules/Character/Motor.hpp"
#include "Modules/Physics/Scene.hpp"
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/ScaledShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/CollisionDispatch.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <meshoptimizer.h>
#include <algorithm>
#include <array>
#include <thread>
#include <exception>
#include <atomic>
#include <map>
#include <cmath>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace be::character {
namespace {
using namespace JPH;
using physics::j;using physics::g;
constexpr ObjectLayer structure=physics::layer::level,obstacles=physics::layer::wade; // What stops a character.
constexpr float slack=.03f; // How far a taller shape may reach into something and still fit.
constexpr float radius=.285f;
RefConst<Shape> capsule(float height){
    return new RotatedTranslatedShape(Vec3(0,height*.5f,0),Quat::sIdentity(),
                                        new CapsuleShape(height*.5f-radius,radius));
}
constexpr double tick=1./120.;
constexpr float Settled=4.74f; // A critically damped motion is 95% there at this over its rate.
struct Piece {
    Box box;
    BodyID id;
    float damage{};
    bool loose{};
};
}
namespace {
// Leaves out what can be moved about and has no side longer than `small`.
struct Large final : BodyFilter {
    explicit Large(float small):small(small){}
    bool ShouldCollideLocked(const Body& b) const override{
        return small<=0||b.GetObjectLayer()!=physics::layer::solid||b.GetShape()->GetLocalBounds().GetSize().ReduceMax()>small;
    }
    float small;
};
// In a shared world. Jolt pushes with the whole strength at every contact and
// every pass of its solver, so that a child could shift a wardrobe. Here one
// step is one push, shared by all that is in the way.
struct HandsOff final : CharacterContactListener {
    void OnContactAdded(const CharacterVirtual*,const CharacterContact&,CharacterContactSettings& s) override{s.mCanReceiveImpulses=false;}
    void OnContactPersisted(const CharacterVirtual*,const CharacterContact&,CharacterContactSettings& s) override{s.mCanReceiveImpulses=false;}
};
void lean(PhysicsSystem& scene,const CharacterVirtual& pawn,float strength,float stature,float dt){
    struct Load {BodyID body;Vec3 into,at;float impulse;};
    std::array<Load,8> loads;
    size_t count=0;
    const Vec3 wanted=pawn.GetLinearVelocity();
    const float feet=pawn.GetPosition().GetY();
    for(const auto& c:pawn.GetActiveContacts()){
        if(!c.mHadCollision||c.mWasDiscarded||c.mIsSensorB||c.mMotionTypeB!=EMotionType::Dynamic)continue;
        Vec3 into(-c.mContactNormal.GetX(),0,-c.mContactNormal.GetZ());
        const float level=into.Length();
        if(level<.5f)continue; // Underfoot.
        into/=level;
        BodyLockRead lock(scene.GetBodyLockInterface(),c.mBodyB);
        if(!lock.Succeeded())continue;
        const Body& body=lock.GetBody();
        // Hands reach for the height of its middle, or it would be toppled.
        const Vec3 middle=body.GetCenterOfMassPosition();
        const Vec3 at(c.mPosition.GetX(),std::clamp(middle.GetY(),feet+.25f*stature,feet+1.3f*stature),c.mPosition.GetZ());
        const float lag=(wanted-body.GetPointVelocity(at)).Dot(into);
        if(lag<=0)continue;
        const Vec3 arm=(at-middle).Cross(into);
        const float ease=body.GetMotionProperties()->GetInverseMass()+body.GetInverseInertia().Multiply3x3(arm).Dot(arm);
        const Load load{c.mBodyB,into,at,lag/ease};
        const auto known=std::find_if(loads.begin(),loads.begin()+count,[&](const Load& l){return l.body==load.body;});
        if(known!=loads.begin()+count){if(load.impulse>known->impulse)*known=load;}
        else if(count<loads.size())loads[count++]=load;
    }
    float sum=0;
    for(size_t k=0;k<count;++k)sum+=loads[k].impulse;
    const float share=std::min(1.f,strength*dt/std::max(sum,1e-9f));
    for(size_t k=0;k<count;++k)scene.GetBodyInterface().AddImpulse(loads[k].body,loads[k].into*loads[k].impulse*share,loads[k].at);
}
constexpr float Adult=250; // Newtons.
}
struct Motor::Impl {
    const Motor* self{};
    // Without a world to share, the motor has one of its own and steps it itself.
    const bool own;
    std::shared_ptr<physics::World> world;
    physics::Scene& stage;
    PhysicsSystem& scene;
    TempAllocator& temp;
    int outline=-1;     // By which loose things feel the character, in a shared world.
    float strength=Adult;
    HandsOff handsOff;
    RefConst<Shape> high=capsule(1.78f),low=capsule(1.13f);
    float stature=1.f;
    Ref<CharacterVirtual> pawn;
    CharacterVsCharacterCollisionSimple crowd;
    struct Agent {Ref<CharacterVirtual> pawn;Motion state;glm::vec2 horizontal{};float stature=1;double accumulator{};int outline=-1;float strength=Adult;bool low{};};
    std::vector<std::unique_ptr<Agent>> agents;
    std::unordered_map<uint32_t,std::vector<Piece>> regions;
    Motion state;
    glm::vec2 horizontal{},surge{}; // Speed along the ground, and how fast it changes.
    float spin{};                   // Turning speed in rad/s.
    float twist{};                  // How far it has turned since it left the ground.
    Movement ways;
    VaultLimits vaults;
    double accumulator{};
    float jumpBuffer{},windup{},coyote{},climbSeconds{},climbHeading{};
    float footing{}; // Feet height at the last ground contact. Limits ledges reached mid-air.
    bool requestClimb{},pressed{}; // Pressed: a new jump press, checked for a ledge on the next tick only.
    bool clearBody(glm::vec3 from,glm::vec3 to) const {
        if(glm::distance(from,to)<.0001f)return true;
        const float half=.89f*stature;
        CapsuleShape shape(half-radius,radius-.022f);
        shape.SetEmbedded();
        RShapeCast cast(&shape,Vec3::sReplicate(1.f),
            RMat44::sTranslation(j(from)+Vec3(0,half+.017f,0)),j(to-from));
        ClosestHitCollisionCollector<CastShapeCollector> hit;
        scene.GetNarrowPhaseQuery().CastShape(cast,castSettings(),RVec3::sZero(),hit,
            scene.GetDefaultBroadPhaseLayerFilter(obstacles),scene.GetDefaultLayerFilter(obstacles));
        return !hit.HadHit();
    }
    Sweep sweep(glm::vec3 from,glm::vec3 to,float r,float small=0) const {
        const auto delta=to-from;
        const float length=glm::length(delta);
        if(length<.0001f)return {1,to};
        SphereShape sphere(r);
        sphere.SetEmbedded();
        RShapeCast cast(&sphere,Vec3::sReplicate(1.f),RMat44::sTranslation(j(from)),j(delta));
        ClosestHitCollisionCollector<CastShapeCollector> hit;
        scene.GetNarrowPhaseQuery().CastShape(cast,castSettings(),RVec3::sZero(),hit,
            scene.GetDefaultBroadPhaseLayerFilter(obstacles),scene.GetDefaultLayerFilter(obstacles),Large(small));
        if(!hit.HadHit())return {1,to};
        const auto n=-hit.mHit.mPenetrationAxis.NormalizedOr(Vec3(0,-1,0));
        return {std::max(0.f,hit.mHit.mFraction-.025f/length),g(hit.mHit.mContactPointOn2),g(n)};
    }
    // Starts a mantle onto a flat top facing the given heading. The top must lie
    // within one standing reach of `floor`. In the air the probe starts at the
    // feet, so a jump that falls short of a ledge still mounts it.
    bool mount(float heading,float floor,bool airborne){
        auto& p=state;
        const glm::vec3 up{0,1,0},forward{std::sin(heading),0,-std::cos(heading)};
        const float ceiling=floor+1.73f*stature;
        const float lowest=p.feet.y+(airborne?.08f:.365f);
        if(ceiling<lowest)return false;
        const glm::vec3 base=p.feet+up*(airborne?.06f:.342f);
        const auto wall=sweep(base,base+forward*(.88f*stature+.17f),.054f);
        if(wall.fraction>=1||std::abs(wall.normal.y)>.32f||glm::dot(forward,wall.normal)>-.63f)return false;
        auto inward=-wall.normal;inward.y=0;inward=glm::normalize(inward);
        const float bottom=p.feet.y+(airborne?.02f:.237f);
        auto support=[&](glm::vec3 at){
            at.y=ceiling+.12f;
            return sweep(at,{at.x,bottom,at.z},.045f);
        };
        // The edge of the top is the first surface to stand on inward from the wall.
        // Rounded tops such as a covered car slope away from the wall before they level out.
        const auto standable=[&](const Sweep& h){
            return h.fraction<1&&h.normal.y>=.7f&&h.point.y<=ceiling&&h.point.y>=lowest;
        };
        Sweep lip{};float depth=-1;
        for(float d:{.10f,.18f,.26f,.34f,.42f}){
            const auto hit=support(wall.point+inward*d);
            if(standable(hit)){lip=hit;depth=d;break;}
        }
        if(depth<0)return false;
        const auto goal=support(wall.point+inward*(depth+radius+.005f));
        if(!standable(goal)||std::abs(goal.point.y-lip.point.y)>.16f)return false;
        const auto lateral=glm::cross(inward,up);
        for(float k:{-.18f,.18f}){
            auto side=support(goal.point+lateral*k);
            if(side.fraction>=1||std::abs(side.point.y-goal.point.y)>.16f)return false;
        }
        const auto dest=goal.point+up*.008f;
        auto start=wall.point-inward*(radius+.045f);
        start.y=p.feet.y;
        const auto above=glm::vec3(start.x,dest.y+.022f,start.z);
        if(!clearBody(p.feet,start)||!clearBody(start,above)||!clearBody(above,dest+up*.022f)
           ||!clearBody(dest+up*.022f,dest))return false;
        p.climbBase=start;
        p.climbStart=p.feet;p.climbGoal=dest;
        p.ledge=lip.point-inward*.074f;
        p.climbing=true;p.climbProgress=0;p.grounded=false;p.speed=0;p.velocity={};p.landing=0;p.takeoff=0;
        climbHeading=std::atan2(inward.x,-inward.z);
        climbSeconds=.536f+.427f*(dest.y-p.feet.y)/stature;
        horizontal=surge={};spin=0;coyote=jumpBuffer=windup=0;pressed=false;
        pawn->SetLinearVelocity(Vec3::sZero());
        return true;
    }
    // Whether the body, low as over an obstacle, gets on. A little thinner than the one the way was found for.
    bool clearLow(glm::vec3 from,glm::vec3 to,float size) const {
        for(float h:{radius,.565f*size,1.13f*size-radius})
            if(sweep(from+glm::vec3(0,h+.012f,0),to+glm::vec3(0,h+.012f,0),radius-.065f).fraction<1)return false;
        return true;
    }
    void refresh(CharacterVirtual& body){
        body.RefreshContacts(scene.GetDefaultBroadPhaseLayerFilter(obstacles),scene.GetDefaultLayerFilter(obstacles),{},{},temp);
    }
    static void set(Motion& p,const Vault& v){
        p.vault=v;p.vaultTime=0;p.vaulting=p.climbing=true;p.climbProgress=0;
        p.grounded=false;p.landing=p.takeoff=0;
    }
    bool begin(const Vault& v){
        if(state.climbing||!state.grounded)return false;
        set(state,v);
        if(pawn->SetShape(low,slack,scene.GetDefaultBroadPhaseLayerFilter(obstacles),scene.GetDefaultLayerFilter(obstacles),{},{},temp))state.crouched=true;
        surge={};spin=0;coyote=jumpBuffer=windup=0;pressed=false;
        return true;
    }
    // One step on the way over something. Leaves the body with the speed it comes out with.
    void pass(CharacterVirtual& body,Motion& p,glm::vec2& level,float size){
        constexpr float dt=float(tick);
        const float whole=p.vault.seconds();
        p.vaultTime=std::min(whole,p.vaultTime+dt);
        p.climbProgress=p.vaultTime/whole;
        const auto next=p.vault.at(p.vaultTime);
        p.stance=glm::smoothstep(.05f,.4f,p.climbProgress)*(1.f-glm::smoothstep(.75f,1.f,p.climbProgress));
        p.facing+=std::clamp(std::remainder(p.vault.heading-p.facing,6.2831853f),-dt*11.f,dt*11.f);
        const bool held=!clearLow(p.feet,next,size),done=p.vaultTime>=whole;
        if(held)p.velocity={};
        else{p.velocity=(next-p.feet)/dt;p.feet=next;}
        level={p.velocity.x,p.velocity.z};
        p.speed=glm::length(level);p.distance+=p.speed*dt;
        body.SetPosition(j(p.feet));body.SetLinearVelocity(held||done?j(p.velocity):Vec3::sZero());
        if(!held&&!done)return;
        p.vaulting=p.climbing=false;p.climbProgress=0;
        refresh(body);
        p.grounded=!held&&!p.vault.falls&&body.GetGroundState()==CharacterBase::EGroundState::OnGround;
        if(p.grounded)p.landing=p.vault.running?.4f:.25f;
    }
    static std::shared_ptr<physics::World> alone(){
        physics::Options o;
        o.threads=0;o.step=tick;o.faint=1e9f;
        return std::make_shared<physics::World>(o);
    }
    explicit Impl(std::shared_ptr<physics::World> shared):own(!shared),world(own?alone():std::move(shared)),
        stage(physics::Access::scene(*world)),scene(stage.system),temp(stage.temp){}
    // Tells the shared world where a character went.
    void show(int& walker,glm::vec3 feet,float height,uint64_t tag){
        if(own)return;
        if(walker<0)walker=stage.addWalker(height,feet,tag);
        else stage.moveWalker(walker,feet,height);
    }
    void show(){show(outline,state.feet,(state.crouched?1.1f:1.7f)*stature,physics::Walker);}
    ~Impl(){
        if(outline>=0)stage.removeWalker(outline);
        for(auto& a:agents)if(a&&a->outline>=0)stage.removeWalker(a->outline);
        pawn=nullptr;
        for(auto& a:agents)if(a)crowd.Remove(a->pawn);
        if(pawn)crowd.Remove(pawn);
        agents.clear();
        while(!regions.empty())remove(regions.begin()->first);
        while(!surfaces.empty())remove(surfaces.begin()->first);
    }
    // Authored meshes are often single planes such as fences and shutters, and
    // their winding is not reliable. Queries hit both sides of a triangle.
    static ShapeCastSettings castSettings(){
        ShapeCastSettings s;
        s.mBackFaceModeTriangles=EBackFaceMode::CollideWithBackFaces;
        return s;
    }
    std::unordered_map<uint32_t,std::vector<BodyID>> surfaces;
    bool remove(uint32_t key){
        auto& api=scene.GetBodyInterface();
        bool found=false;
        if(const auto it=regions.find(key);it!=regions.end()){
            for(auto& part:it->second){api.RemoveBody(part.id);api.DestroyBody(part.id);}
            regions.erase(it);found=true;
        }
        if(const auto it=surfaces.find(key);it!=surfaces.end()){
            for(auto id:it->second){api.RemoveBody(id);api.DestroyBody(id);}
            surfaces.erase(it);found=true;
        }
        return found;
    }
    // Turns the body toward a heading.
    void turn(float goal,float dt){
        const float quick=glm::length(horizontal)/ways.sprint.forward;
        const float most=glm::mix(ways.turn,ways.turnSprinting,glm::smoothstep(.2f,.9f,quick));
        float off=std::remainder(goal-state.facing,6.2831853f);
        if(ways.turnTime<=0){state.facing+=glm::clamp(off,-dt*most,dt*most);spin=0;return;}
        // Half way round both ways are as long. The one begun stays.
        if(std::abs(off)>2.4f&&off*spin<0&&std::abs(spin)>.6f)off+=std::copysign(6.2831853f,spin);
        // A quarter of the time to gather speed, however far it is to go.
        const float w=Settled/ways.turnTime,gain=4*most/ways.turnTime;
        spin=glm::clamp(spin+glm::clamp(w*w*off-2*w*spin,-gain,gain)*dt,-most,most);
        state.facing+=spin*dt;
    }
    void step(const Drive& drive){
        constexpr float dt=float(tick);
        auto& p=state;
        p.landing=std::max(0.f,p.landing-dt*3.95f);
        if(p.vaulting){
            pass(*pawn,p,horizontal,stature);
            if(p.grounded)footing=p.feet.y;
            if(own)world->update(tick);
            return;
        }
        if(p.climbing){
            const float f=std::min(1.f,p.climbProgress+dt/climbSeconds);
            const auto crest=glm::vec3(p.climbBase.x,p.climbGoal.y+.022f,p.climbBase.z);
            auto next=glm::mix(p.climbStart,p.climbBase,glm::smoothstep(.0f,.145f,f));
            next=glm::mix(next,crest,glm::smoothstep(.145f,.637f,f));
            next=glm::mix(next,p.climbGoal+glm::vec3(0,.022f,0),glm::smoothstep(.637f,.944f,f));
            next.y-=.022f*glm::smoothstep(.944f,1.f,f);
            p.facing+=std::clamp(std::remainder(climbHeading-p.facing,6.2831853f),-dt*13.f,dt*13.f);
            if(!clearBody(p.feet,next)){
                p.climbing=false;p.climbProgress=0;p.velocity={};
            }else{
                p.velocity=(next-p.feet)/dt;p.feet=next;
                pawn->SetPosition(j(next));pawn->SetLinearVelocity(Vec3::sZero());
                p.climbProgress=f;
                if(f>=1){
                    p.climbing=false;p.velocity={};p.landing=.55f;
                    pawn->RefreshContacts(scene.GetDefaultBroadPhaseLayerFilter(obstacles),scene.GetDefaultLayerFilter(obstacles),{},{},temp);
                    p.grounded=pawn->GetGroundState()==CharacterBase::EGroundState::OnGround;
                    footing=p.feet.y;
                }
            }
            if(own)world->update(tick);
            return;
        }
        const auto broad=scene.GetDefaultBroadPhaseLayerFilter(obstacles);
        const auto filter=scene.GetDefaultLayerFilter(obstacles);
        if(p.crouched!=drive.crouch && pawn->SetShape(drive.crouch?low:high,
           slack,broad,filter,{},{},temp))p.crouched=drive.crouch;
        p.blocked=p.crouched&&!drive.crouch;
        p.stance+=glm::clamp(float(p.crouched)-p.stance,-dt*4.8f,dt*6.2f);
        const float c=std::cos(drive.heading),s=std::sin(drive.heading);
        const auto input=stick(drive.movement,0);
        const glm::vec2 dir{input.x*c+input.y*s,input.x*s-input.y*c};
        auto now=p;
        now.velocity={horizontal.x,0,horizontal.y}; // Without what a slope or a wall takes away.
        const auto want=wish(ways,drive,now);
        const auto delta=want.velocity-horizontal;
        const bool afoot=p.grounded||coyote>0; // A step down a curb is no jump.
        if(afoot&&want.seconds>0){
            // Critically damped, so it eases in, never overshoots and takes up new wishes midway.
            const float w=Settled/want.seconds,e=std::exp(-w*dt);
            const auto pull=surge-delta*w;
            horizontal=want.velocity+(pull*dt-delta)*e;
            surge=(surge-pull*w*dt)*e;
            if(glm::length(input)<.01f&&glm::length(horizontal)<.04f)horizontal=surge={};
        }else{
            const float accel=!p.grounded?ways.drift:(glm::dot(dir,horizontal)<=0?ways.brake:ways.push);
            horizontal+=delta*std::min(1.f,accel*dt/std::max(.0001f,glm::length(delta)));
            surge={};
        }
        const float faced=p.facing,rate=std::abs(spin);
        if(drive.face){
            // Where turns take time, one that begins from rest gathers speed too, as after a landing.
            const float most=ways.turnTime>0?std::min(14.f,std::abs(spin)+56.f/ways.turnTime*dt):14.f;
            const float by=glm::clamp(std::remainder(drive.heading-p.facing,6.2831853f),-dt*most,dt*most);
            p.facing+=by;spin=by/dt;
        }else turn(glm::length(dir)>.05f?std::atan2(dir.x,-dir.y):p.facing,dt);
        if(afoot)twist=0;
        else if(std::min(ways.turnInAir,ways.twistInAir)<Movement{}.turnInAir){
            // Gathers speed, eases out at the end, and a faster turn from the ground soon dies away.
            float by=p.facing-faced;
            const float left=std::max(0.f,ways.twistInAir-(by<0?-twist:twist));
            const float most=std::min({std::max(ways.turnInAir,rate*std::exp(-dt/.06f)),rate+ways.turnInAir/.12f*dt,left/.1f});
            by=glm::clamp(by,-dt*most,dt*most);
            p.facing=faced+by;twist+=by;spin=by/dt;
        }
        if(p.grounded)coyote=.083f;
        else coyote=std::max(0.f,coyote-dt);
        // Jump doubles as the climb button, checked once per press. Standing still,
        // it reaches ahead of the body, then toward the view within a quarter turn.
        // In the air a second press mounts a ledge within the standing reach.
        if(pressed){
            pressed=false;
            const bool moving=glm::length(dir)>.3f;
            const float travel=moving?std::atan2(dir.x,-dir.y):p.facing;
            const bool airborne=!p.grounded;
            const float floor=airborne?std::min(p.feet.y,footing):p.feet.y;
            if(windup==0 && !p.crouched && (!airborne||pawn->GetLinearVelocity().GetY()>-4.5f)){
                // On the move, over whatever there is ground behind. Else up onto it, if that goes.
                const auto over=[&](float way){
                    const auto v=airborne?std::nullopt:findVault(*self,p.feet,way,glm::length(horizontal),stature,vaults);
                    return v&&begin(*v);
                };
                bool mounted=(moving&&over(travel))||mount(travel,floor,airborne);
                const bool looks=!moving&&std::abs(std::remainder(drive.heading-p.facing,6.2831853f))<1.5708f;
                if(!mounted&&looks)mounted=mount(drive.heading,floor,airborne);
                if(!mounted&&!moving)mounted=over(travel);
                if(!mounted&&looks)mounted=over(drive.heading);
                if(mounted)return;
            }
        }
        if(jumpBuffer>0 && coyote>0 && windup==0 && !p.crouched){
            windup=.089f;jumpBuffer=0;
        }
        jumpBuffer=std::max(0.f,jumpBuffer-dt);
        float vy=p.grounded?0.f:std::max(-45.f,pawn->GetLinearVelocity().GetY());
        const bool wasGrounded=p.grounded;
        if(windup>0){
            windup=std::max(0.f,windup-dt);
            p.takeoff=1-windup/.089f;
            if(windup==0){
                if(!p.crouched)vy=4.06f*std::sqrt(stature);
                p.takeoff=0;coyote=0;
            }
        }
        pawn->SetLinearVelocity(Vec3(horizontal.x,vy+scene.GetGravity().GetY()*dt,horizontal.y));
        CharacterVirtual::ExtendedUpdateSettings stairs;
        stairs.mWalkStairsStepUp=Vec3(0,vy>0?0.f:.325f,0);
        stairs.mStickToFloorStepDown=Vec3(0,vy>0?0.f:-.345f,0);
        pawn->ExtendedUpdate(dt,scene.GetGravity(),stairs,broad,filter,{},{},temp);
        if(!own)lean(scene,*pawn,strength,stature,dt);
        const auto next=g(pawn->GetPosition());
        p.velocity=(next-p.feet)/dt;
        p.feet=next;
        p.grounded=vy<=0&&pawn->GetGroundState()==CharacterBase::EGroundState::OnGround;
        if(p.grounded)footing=p.feet.y;
        if(!wasGrounded&&p.grounded&&vy<-.8f)p.landing=std::clamp(-vy/4.25f,.22f,1.f);
        const glm::vec2 actual{p.velocity.x,p.velocity.z};
        p.speed=glm::length(actual);
        p.distance+=p.speed*dt;
        // Keep desired speed separate from displacement projected onto a slope.
        if(p.grounded && glm::length(input)<.01f && p.speed<.01f)horizontal=surge={};
        if(own)world->update(tick);
    }
};
Motor::Motor():Motor(nullptr){}
Motor::Motor(std::shared_ptr<physics::World> world){
    physics::startJolt();
    impl=std::make_unique<Impl>(std::move(world));
    impl->self=this;
    reset({});
}
Motor::~Motor()=default;
void Motor::load(uint32_t key,std::span<const Box> boxes){
    auto& x=*impl;
    if(x.regions.contains(key))throw std::logic_error("Duplicate physics region");
    for(auto& box:boxes)if(glm::any(glm::lessThanEqual(box.half,glm::vec3(.001f))))
        throw std::invalid_argument("Invalid collision box");
    auto& parts=x.regions[key];
    try {
        parts.reserve(boxes.size());
        auto& api=x.scene.GetBodyInterface();
        for(const auto& b:boxes){
            auto half=b.half;
            const float edge=std::min({.012f,half.x*.4f,half.y*.4f,half.z*.4f});
            BodyCreationSettings cfg(new BoxShape(j(half),edge),j(b.center),j(b.rotation),EMotionType::Static,structure);
            cfg.mAllowDynamicOrKinematic=b.toughness>0;
            if(cfg.mAllowDynamicOrKinematic){
                cfg.mOverrideMassProperties=EOverrideMassProperties::CalculateInertia;
                cfg.mMassPropertiesOverride.mMass=8.f*half.x*half.y*half.z*470.f;
            }
            cfg.mFriction=.72f;
            const auto id=api.CreateAndAddBody(cfg,EActivation::DontActivate);
            if(id.IsInvalid())throw std::runtime_error("Out of physics bodies");
            parts.push_back({b,id});
        }
    } catch(...){x.remove(key);throw;}
}
size_t Motor::loadMesh(uint32_t key,std::span<const glm::vec3> positions,std::span<const uint32_t> triangles,float cell){
    auto& x=*impl;
    if(x.regions.contains(key)||x.surfaces.contains(key))throw std::logic_error("Duplicate physics region");
    if(triangles.size()%3)throw std::invalid_argument("Triangle list length is not a multiple of three");
    if(!(cell>0))throw std::invalid_argument("Invalid mesh cell size");
    // Split by triangle centre into square cells so the broad phase can skip
    // most of a large level. Each cell becomes one static mesh body.
    std::unordered_map<uint64_t,std::vector<uint32_t>> cells;
    for(size_t t=0;t<triangles.size();t+=3){
        const auto a=triangles[t],b=triangles[t+1],c=triangles[t+2];
        if(a>=positions.size()||b>=positions.size()||c>=positions.size())throw std::out_of_range("Triangle index out of range");
        const auto& pa=positions[a];const auto& pb=positions[b];const auto& pc=positions[c];
        if(glm::length(glm::cross(pb-pa,pc-pa))<1e-9f)continue; // Degenerate.
        const glm::vec3 centre=(pa+pb+pc)/3.f;
        const auto ix=uint64_t(uint32_t(int32_t(std::floor(centre.x/cell)))),iz=uint64_t(uint32_t(int32_t(std::floor(centre.z/cell))));
        auto& list=cells[ix<<32|iz];
        list.insert(list.end(),{a,b,c});
    }
    auto& bodies=x.surfaces[key];
    try{
        auto& api=x.scene.GetBodyInterface();
        size_t total=0;
        for(const auto& [id,list]:cells){
            // Compact the vertices this cell uses.
            std::unordered_map<uint32_t,uint32_t> remap;
            VertexList vertices;IndexedTriangleList faces;
            const auto local=[&](uint32_t i){
                const auto [it,added]=remap.try_emplace(i,uint32_t(vertices.size()));
                if(added)vertices.push_back(Float3(positions[i].x,positions[i].y,positions[i].z));
                return it->second;
            };
            for(size_t t=0;t<list.size();t+=3)faces.push_back(IndexedTriangle(local(list[t]),local(list[t+1]),local(list[t+2])));
            MeshShapeSettings settings(std::move(vertices),std::move(faces));
            settings.mActiveEdgeCosThresholdAngle=std::cos(glm::radians(8.f));
            auto shape=settings.Create();
            if(shape.HasError())continue; // A cell that collapsed to nothing.
            BodyCreationSettings cfg(shape.Get(),RVec3::sZero(),Quat::sIdentity(),EMotionType::Static,structure);
            cfg.mFriction=.72f;
            const auto body=api.CreateAndAddBody(cfg,EActivation::DontActivate);
            if(body.IsInvalid())throw std::runtime_error("Out of physics bodies");
            bodies.push_back(body);total+=list.size()/3;
        }
        x.scene.OptimizeBroadPhase();
        return total;
    }catch(...){x.remove(key);throw;}
}
namespace {
// A model's collision shape, simplified as far as it stays within `limit` of the
// render surface, measured both ways rather than taken from the simplifier's estimate.
struct Cooked {
    RefConst<Shape> shape;
    size_t source{},kept{};
    float error{};   // Largest deviation allowed by the accepted pass, in model units.
    int passes{};
    bool exact{};    // Kept the render triangles as they are.
};
RefConst<Shape> meshShape(const std::vector<glm::vec3>& points,std::span<const unsigned> indices,size_t& kept){
    VertexList vertices;
    vertices.reserve(points.size());
    for(const auto& p:points)vertices.push_back(Float3(p.x,p.y,p.z));
    IndexedTriangleList faces;
    for(size_t t=0;t+2<indices.size();t+=3){
        const auto &a=points[indices[t]],&b=points[indices[t+1]],&c=points[indices[t+2]];
        if(glm::length(glm::cross(b-a,c-a))<1e-10f)continue;
        faces.push_back(IndexedTriangle(indices[t],indices[t+1],indices[t+2]));
    }
    kept=faces.size();
    if(faces.empty())return nullptr;
    MeshShapeSettings settings(std::move(vertices),std::move(faces));
    settings.mActiveEdgeCosThresholdAngle=std::cos(glm::radians(8.f));
    auto shape=settings.Create();
    kept=settings.mIndexedTriangles.size();
    return shape.HasError()?nullptr:shape.Get();
}
// True when every point lies within `limit` of the shape's surface, from either side.
bool within(const Shape& shape,const std::vector<glm::vec3>& points,float limit){
    SphereShape probe(std::max(limit*1e-3f,1e-6f));
    probe.SetEmbedded();
    CollideShapeSettings settings;
    settings.mMaxSeparationDistance=limit;
    settings.mBackFaceMode=EBackFaceMode::CollideWithBackFaces;
    settings.mActiveEdgeMode=EActiveEdgeMode::CollideWithAll;
    for(const auto& p:points){
        AnyHitCollisionCollector<CollideShapeCollector> hit;
        CollisionDispatch::sCollideShapeVsShape(&probe,&shape,Vec3::sReplicate(1),Vec3::sReplicate(1),
            Mat44::sTranslation(Vec3(p.x,p.y,p.z)),Mat44::sIdentity(),SubShapeIDCreator(),SubShapeIDCreator(),settings,hit);
        if(!hit.HadHit())return false;
    }
    return true;
}
std::vector<glm::vec3> centres(const std::vector<glm::vec3>& points,std::span<const unsigned> indices,bool edges){
    std::vector<glm::vec3> out;
    out.reserve(indices.size()/3*(edges?4:1));
    for(size_t t=0;t+2<indices.size();t+=3){
        const auto &a=points[indices[t]],&b=points[indices[t+1]],&c=points[indices[t+2]];
        out.push_back((a+b+c)/3.f);
        if(edges)out.insert(out.end(),{(a+b)*.5f,(b+c)*.5f,(c+a)*.5f});
    }
    return out;
}
Cooked cookModel(const CollisionModel& model,float limit){
    Cooked out;
    out.source=model.triangles.size()/3;
    // Weld by position: render meshes split vertices at UV and normal seams.
    std::vector<unsigned> remap(model.positions.size());
    const size_t unique=meshopt_generateVertexRemap(remap.data(),model.triangles.data(),model.triangles.size(),
                                                    model.positions.data(),model.positions.size(),sizeof(glm::vec3));
    std::vector<glm::vec3> points(unique);
    meshopt_remapVertexBuffer(points.data(),model.positions.data(),model.positions.size(),sizeof(glm::vec3),remap.data());
    std::vector<unsigned> welded(model.triangles.size());
    meshopt_remapIndexBuffer(welded.data(),model.triangles.data(),model.triangles.size(),remap.data());
    size_t whole=0;
    const auto exact=meshShape(points,welded,whole);
    if(!exact)return out;
    out.shape=exact;out.kept=whole;out.exact=true;
    if(limit<=0)return out;
    // Original vertices, triangle centres and edge midpoints must lie on the
    // simplified surface, and the simplified triangles' on the original one.
    auto source=points;
    {
        auto middle=centres(points,welded,true);
        source.insert(source.end(),middle.begin(),middle.end());
    }
    const float extent=std::max(1e-6f,meshopt_simplifyScale(&points[0].x,points.size(),sizeof(glm::vec3)));
    float target=limit/extent;
    for(int pass=1;pass<=3;++pass,target/=3){
        out.passes=pass;
        std::vector<unsigned> kept(welded.size());
        float error=0;
        kept.resize(meshopt_simplify(kept.data(),welded.data(),welded.size(),&points[0].x,points.size(),sizeof(glm::vec3),
                                     0,target,meshopt_SimplifyLockBorder,&error));
        if(kept.size()*10>welded.size()*9)break; // Barely smaller: keep the render triangles.
        size_t count=0;
        const auto shape=meshShape(points,kept,count);
        if(!shape||!within(*shape,source,limit)||!within(*exact,centres(points,kept,true),limit))continue;
        out.shape=shape;out.kept=count;out.exact=false;out.error=limit;
        return out;
    }
    out.passes=std::max(out.passes,1);
    return out;
}
} // namespace
struct Collision::Impl {
    std::vector<RefConst<Shape>> cells;
    CookReport report;
};
const CookReport& Collision::report() const{return impl->report;}
Collision Collision::cook(std::span<const CollisionModel> models,std::span<const Placement> placements,float tolerance,float cell){
    physics::startJolt();
    if(!(tolerance>=0))throw std::invalid_argument("Invalid collision tolerance");
    if(!(cell>0))throw std::invalid_argument("Invalid collision cell size");
    std::vector<float> largest(models.size(),0.f);
    for(const auto& p:placements){
        if(p.model>=models.size())throw std::out_of_range("Placement names a missing model");
        if(!(p.scale>0)||!std::isfinite(p.scale))throw std::invalid_argument("Invalid placement scale");
        largest[p.model]=std::max(largest[p.model],p.scale);
    }
    for(size_t i=0;i<models.size();++i){
        const auto& model=models[i];
        if(model.triangles.size()%3)throw std::invalid_argument("Triangle list length is not a multiple of three");
        for(auto t:model.triangles)if(t>=model.positions.size())throw std::out_of_range("Triangle index out of range");
    }
    // Models are independent, so they cook in parallel.
    std::vector<Cooked> cooked(models.size());
    std::vector<std::exception_ptr> failures(models.size());
    std::atomic<size_t> next{0};
    const auto work=[&]{
        for(size_t i;(i=next++)<models.size();){
            if(largest[i]==0||models[i].triangles.size()<3)continue; // Not placed, or empty.
            try{cooked[i]=cookModel(models[i],tolerance/largest[i]);}catch(...){failures[i]=std::current_exception();}
        }
    };
    {
        std::vector<std::jthread> pool;
        const unsigned threads=std::clamp(std::thread::hardware_concurrency(),1u,16u);
        for(unsigned t=1;t<threads&&t<models.size();++t)pool.emplace_back(work);
        work();
    }
    for(auto& f:failures)if(f)std::rethrow_exception(f);
    const auto out=std::make_shared<Impl>();
    auto& report=out->report;
    std::vector<RefConst<Shape>> shapes(models.size());
    for(size_t i=0;i<models.size();++i){
        auto& c=cooked[i];
        if(!c.shape)continue;
        shapes[i]=c.shape;
        ++report.models;
        report.sourceTriangles+=c.source;
        report.cookedTriangles+=c.kept;
        report.worstError=std::max(report.worstError,c.error*largest[i]);
        report.tightened+=c.passes>1&&!c.exact;
        report.exact+=c.exact&&tolerance>0;
    }
    // Every placement references its model's shape. Placements near each other
    // share one compound body, so the broad phase sees cells, not props.
    std::map<std::pair<int,int>,Ref<StaticCompoundShapeSettings>> groups;
    for(const auto& p:placements){
        RefConst<Shape> shape=shapes[p.model];
        if(!shape)continue;
        if(std::abs(p.scale-1)>1e-5f)shape=new ScaledShape(shape,Vec3::sReplicate(p.scale));
        auto& group=groups[{int(std::floor(p.position.x/cell)),int(std::floor(p.position.z/cell))}];
        if(!group)group=new StaticCompoundShapeSettings;
        group->AddShape(j(p.position),j(glm::angleAxis(p.yaw,glm::vec3(0,1,0))),shape);
    }
    for(const auto& [at,group]:groups){
        auto shape=group->Create();
        if(shape.HasError())throw std::runtime_error("Collision cell failed: "+std::string(shape.GetError().c_str()));
        out->cells.push_back(shape.Get());
    }
    report.bodies=out->cells.size();
    Collision made;
    made.impl=out;
    return made;
}
void Motor::load(uint32_t key,const Collision& collision,glm::vec3 at){
    auto& x=*impl;
    if(!collision)throw std::invalid_argument("Collision was never cooked");
    if(x.regions.contains(key)||x.surfaces.contains(key))throw std::logic_error("Duplicate physics region");
    auto& bodies=x.surfaces[key];
    try{
        auto& api=x.scene.GetBodyInterface();
        for(const auto& shape:collision.impl->cells){
            BodyCreationSettings cfg(shape.GetPtr(),j(at),Quat::sIdentity(),EMotionType::Static,structure);
            cfg.mFriction=.72f;
            const auto body=api.CreateAndAddBody(cfg,EActivation::DontActivate);
            if(body.IsInvalid())throw std::runtime_error("Out of physics bodies");
            bodies.push_back(body);
        }
        x.scene.OptimizeBroadPhase();
    }catch(...){x.remove(key);throw;}
}
CookReport Motor::loadModels(uint32_t key,std::span<const CollisionModel> models,std::span<const Placement> placements,
                             float tolerance,float cell){
    if(impl->regions.contains(key)||impl->surfaces.contains(key))throw std::logic_error("Duplicate physics region");
    const auto cooked=Collision::cook(models,placements,tolerance,cell);
    load(key,cooked);
    return cooked.report();
}
bool Motor::unload(uint32_t key){return impl->remove(key);}
void Motor::reset(glm::vec3 feet,float facing){
    auto& x=*impl;
    x.accumulator=0;x.state={};x.horizontal=x.surge={};x.spin=0;x.state.feet=feet;x.state.facing=facing;
    x.jumpBuffer=x.coyote=x.windup=0;x.requestClimb=x.pressed=false;x.footing=feet.y;
    CharacterVirtualSettings settings;
    settings.mShape=x.high;
    settings.mMaxSlopeAngle=glm::radians(44.f);
    settings.mSupportingVolume=Plane(Vec3::sAxisY(),-radius);
    settings.mEnhancedInternalEdgeRemoval=true;
    if(x.pawn)x.crowd.Remove(x.pawn);
    x.pawn=new CharacterVirtual(&settings,j(feet),Quat::sIdentity(),&x.scene);
    x.pawn->SetCharacterVsCharacterCollision(&x.crowd);
    if(!x.own)x.pawn->SetListener(&x.handsOff);
    x.crowd.Add(x.pawn);
    x.show();
    x.pawn->RefreshContacts(x.scene.GetDefaultBroadPhaseLayerFilter(obstacles),x.scene.GetDefaultLayerFilter(obstacles),{},{},x.temp);
    x.state.grounded=x.pawn->GetGroundState()==CharacterBase::EGroundState::OnGround;
}
bool Motor::setStature(float scale){
    if(!(scale>=.65f && scale<=1.4f))throw std::invalid_argument("Character stature outside supported range");
    auto& x=*impl;
    if(x.stature==scale)return true;
    auto high=capsule(1.78f*scale),low=capsule(1.13f*scale);
    const auto fit=[&](const Shape* shape){
        return x.pawn->SetShape(shape,slack,
            x.scene.GetDefaultBroadPhaseLayerFilter(obstacles),x.scene.GetDefaultLayerFilter(obstacles),{},{},x.temp);
    };
    if(!x.state.crouched&&fit(high)){
        x.state.blocked=false;
    }else{
        if(!fit(low))return false;
        x.state.blocked=!x.state.crouched||x.state.blocked;
        x.state.crouched=true;x.state.stance=1;
    }
    x.high=high;x.low=low;x.stature=scale;
    return true;
}
bool Motor::beginClimb(float heading){
    auto& x=*impl;auto& p=x.state;
    if(!p.grounded||p.crouched||p.climbing||x.windup>0)return false;
    return x.mount(heading,p.feet.y,false);
}
void Motor::setMovement(const Movement& m){
    for(const auto* g:{&m.walk,&m.run,&m.sprint,&m.crouch,&m.crouchSprint})
        if(!(g->forward>0&&g->sideways>0&&g->backward>0&&g->start>=0&&g->stop>=0))throw std::invalid_argument("Invalid gait");
    if(!(m.push>0&&m.brake>0&&m.turn>0&&m.turnSprinting>0&&m.turnTime>=0&&m.backing>=0&&m.backing<=1&&m.drift>=0&&m.turnInAir>=0&&m.twistInAir>=0))
        throw std::invalid_argument("Invalid movement");
    impl->ways=m;
}
const Movement& Motor::movement() const{return impl->ways;}
Wish wish(const Movement& m,const Drive& drive,const Motion& body){
    const auto input=stick(drive.movement,0);
    const float c=std::cos(drive.heading),s=std::sin(drive.heading),push=std::min(1.f,glm::length(input));
    const glm::vec2 now{body.velocity.x,body.velocity.z};
    const float speed=glm::length(now);
    Wish to;
    if(push>1e-4f){
        const glm::vec2 way=input/glm::length(input);
        const glm::vec2 dir{way.x*c+way.y*s,way.x*s-way.y*c};
        // On an ellipse between the speeds ahead and aside, and behind and aside.
        const auto top=[&](const Movement::Gait& g){
            const float along=way.y>=0?g.forward:g.backward;
            if(!drive.face)return g.forward;
            return along==g.sideways?along:1.f/glm::length(glm::vec2(way.x/g.sideways,way.y/along));
        };
        float pace=body.crouched?push*top(drive.sprint?m.crouchSprint:m.crouch):drive.sprint?push*top(m.sprint):
                   push<.5f?2*push*top(m.walk):glm::mix(top(m.walk),top(m.run),2*push-1);
        if(!drive.face&&m.backing<1){
            const float ahead=glm::dot(dir,glm::vec2(std::sin(body.facing),-std::cos(body.facing)));
            pace*=glm::mix(m.backing,1.f,glm::smoothstep(-.6f,.6f,ahead));
        }
        to.velocity=dir*pace;
    }
    // The times belong to the faster of both speeds.
    const bool slower=glm::dot(to.velocity-now,now)<0;
    const auto time=[&](const Movement::Gait& g){return slower?g.stop:g.start;};
    const float quick=std::max(speed,glm::length(to.velocity));
    const auto between=[&](const Movement::Gait& a,const Movement::Gait& b){
        return glm::mix(time(a),time(b),glm::clamp((quick-a.forward)/std::max(.01f,b.forward-a.forward),0.f,1.f));
    };
    to.seconds=body.crouched?between(m.crouch,m.crouchSprint):quick<m.run.forward?between(m.walk,m.run):between(m.run,m.sprint);
    return to;
}
void Motor::update(double dt,const Drive& drive){
    auto& x=*impl;
    if(!x.state.climbing){
        if(drive.jump){x.jumpBuffer=.15f;x.pressed=true;}
        x.requestClimb|=drive.climb;
    }
    x.accumulator+=std::clamp(dt,0.,.1);
    while(x.accumulator+1e-10>=tick){
        if(x.requestClimb){x.requestClimb=false;beginClimb(drive.heading);}
        x.step(drive);x.accumulator-=tick;
    }
    x.show();
}
void Motor::setStrength(float newtons){
    if(!(newtons>=0))throw std::invalid_argument("Invalid strength");
    impl->strength=newtons;
}
void Motor::setAgentStrength(int id,float newtons){
    if(!(newtons>=0))throw std::invalid_argument("Invalid strength");
    impl->agents.at(size_t(id))->strength=newtons;
}
void Motor::shift(glm::vec3 by){
    auto& x=*impl;
    if(x.own)x.world->shift(by);
    const auto move=[&](CharacterVirtual& pawn,Motion& p){
        for(auto* at:{&p.feet,&p.ledge,&p.climbGoal,&p.climbStart,&p.climbBase})*at+=by;
        p.vault.shift(by);
        pawn.SetPosition(j(p.feet));
        pawn.RefreshContacts(x.scene.GetDefaultBroadPhaseLayerFilter(obstacles),x.scene.GetDefaultLayerFilter(obstacles),{},{},x.temp);
    };
    move(*x.pawn,x.state);
    x.footing+=by.y;
    x.show();
    for(auto& a:x.agents)if(a){move(*a->pawn,a->state);x.show(a->outline,a->state.feet,1.7f*a->stature,0);}
    for(auto& [key,parts]:x.regions)for(auto& part:parts)part.box.center+=by;
}
const Motion& Motor::state() const{return impl->state;}
void Motor::setVaults(const VaultLimits& limits){impl->vaults=limits;}
bool Motor::vault(const Vault& v){return impl->begin(v);}
bool Motor::vaultAgent(int id,const Vault& v){
    auto& x=*impl;
    auto& a=*x.agents.at(size_t(id));
    if(a.state.climbing||!a.state.grounded)return false;
    Impl::set(a.state,v);
    a.low|=a.pawn->SetShape(capsule(1.13f*a.stature),slack,x.scene.GetDefaultBroadPhaseLayerFilter(obstacles),x.scene.GetDefaultLayerFilter(obstacles),{},{},x.temp);
    return true;
}
int Motor::addAgent(glm::vec3 feet,float facing,float stature){
    if(!(stature>=.65f&&stature<=1.4f))throw std::invalid_argument("Agent stature outside supported range");
    auto& x=*impl;
    auto a=std::make_unique<Impl::Agent>();
    CharacterVirtualSettings settings;
    settings.mShape=capsule(1.78f*stature);
    settings.mMaxSlopeAngle=glm::radians(44.f);
    settings.mSupportingVolume=Plane(Vec3::sAxisY(),-radius);
    settings.mEnhancedInternalEdgeRemoval=true;
    a->pawn=new CharacterVirtual(&settings,j(feet),Quat::sIdentity(),&x.scene);
    a->pawn->SetCharacterVsCharacterCollision(&x.crowd);
    if(!x.own)a->pawn->SetListener(&x.handsOff);
    a->stature=stature;a->state.feet=feet;a->state.facing=facing;
    a->pawn->RefreshContacts(x.scene.GetDefaultBroadPhaseLayerFilter(obstacles),x.scene.GetDefaultLayerFilter(obstacles),{},{},x.temp);
    a->state.grounded=a->pawn->GetGroundState()==CharacterBase::EGroundState::OnGround;
    x.crowd.Add(a->pawn);
    size_t id=0;
    while(id<x.agents.size()&&x.agents[id])++id;
    x.show(a->outline,feet,1.7f*stature,physics::Walker+1+id);
    if(id==x.agents.size())x.agents.push_back(std::move(a));
    else x.agents[id]=std::move(a);
    return int(id);
}
void Motor::removeAgent(int id){
    auto& x=*impl;
    if(id<0||size_t(id)>=x.agents.size()||!x.agents[size_t(id)])return;
    x.crowd.Remove(x.agents[size_t(id)]->pawn);
    if(const int outline=x.agents[size_t(id)]->outline;outline>=0)x.stage.removeWalker(outline);
    x.agents[size_t(id)].reset();
}
void Motor::moveAgent(int id,double dt,glm::vec2 wanted,float facing){
    auto& x=*impl;
    auto& a=*x.agents.at(size_t(id));
    auto& p=a.state;
    const auto broad=x.scene.GetDefaultBroadPhaseLayerFilter(obstacles);
    const auto filter=x.scene.GetDefaultLayerFilter(obstacles);
    a.accumulator+=std::clamp(dt,0.,.1);
    while(a.accumulator+1e-10>=tick){
        a.accumulator-=tick;
        constexpr float step=float(tick);
        if(p.vaulting){x.pass(*a.pawn,p,a.horizontal,a.stature);continue;}
        if(a.low)a.low=!a.pawn->SetShape(capsule(1.78f*a.stature),slack,broad,filter,{},{},x.temp);
        p.stance=std::max(0.f,p.stance-step*4.f);
        const auto delta=wanted-a.horizontal;
        const float accel=p.grounded?9.f:2.f;
        a.horizontal+=delta*std::min(1.f,accel*step/std::max(.0001f,glm::length(delta)));
        p.facing+=std::clamp(std::remainder(facing-p.facing,6.2831853f),-step*6.f,step*6.f);
        const float vy=p.grounded?0.f:std::max(-45.f,a.pawn->GetLinearVelocity().GetY());
        a.pawn->SetLinearVelocity(Vec3(a.horizontal.x,vy+x.scene.GetGravity().GetY()*step,a.horizontal.y));
        CharacterVirtual::ExtendedUpdateSettings stairs;
        stairs.mWalkStairsStepUp=Vec3(0,.325f,0);
        stairs.mStickToFloorStepDown=Vec3(0,-.345f,0);
        a.pawn->ExtendedUpdate(step,x.scene.GetGravity(),stairs,broad,filter,{},{},x.temp);
        if(!x.own)lean(x.scene,*a.pawn,a.strength,a.stature,step);
        const auto next=g(a.pawn->GetPosition());
        p.velocity=(next-p.feet)/step;
        p.feet=next;
        p.grounded=a.pawn->GetGroundState()==CharacterBase::EGroundState::OnGround;
        p.speed=glm::length(glm::vec2(p.velocity.x,p.velocity.z));
        p.distance+=p.speed*step;
    }
    x.show(a.outline,p.feet,1.7f*a.stature,0);
}
const Motion& Motor::agent(int id) const {return impl->agents.at(size_t(id))->state;}
Sweep Motor::sweep(glm::vec3 from,glm::vec3 to,float r,float small) const {return impl->sweep(from,to,r,small);}
unsigned Motor::impact(uint32_t key,glm::vec3 point,glm::vec3 direction,float reach,float energy){
    if(reach<=0||energy<=0||glm::length(direction)<1e-5f)return 0;
    auto& api=impl->scene.GetBodyInterface();
    unsigned count=0;
    for(auto& part:impl->regions.at(key)){
        const auto& b=part.box;
        if(b.toughness<=0||part.loose)continue;
        const auto local=glm::inverse(b.rotation)*(point-b.center);
        const auto nearest=glm::clamp(local,-b.half,b.half);
        const float weight=1-glm::distance(local,nearest)/reach;
        if(weight<=0)continue;
        part.damage=std::min(1.f,part.damage+energy*weight*weight/b.toughness);
        if(part.damage<1)continue;
        part.loose=true;++count;
        api.SetObjectLayer(part.id,physics::layer::solid);
        api.SetMotionType(part.id,EMotionType::Dynamic,EActivation::Activate);
        // Off-centre impulses drive both translation and spin through the solver.
        api.AddImpulse(part.id,j(glm::normalize(direction)*std::min(26.f,energy*weight*.22f)),j(b.center+b.rotation*nearest));
    }
    return count;
}
Fragment Motor::fragment(uint32_t key,size_t index) const {
    const auto& p=impl->regions.at(key).at(index);
    const auto& api=impl->scene.GetBodyInterface();
    return {g(api.GetPosition(p.id)),g(api.GetRotation(p.id)),p.damage,p.loose};
}
}
