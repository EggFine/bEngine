#include "Runtime/Actors.hpp"
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>

namespace be::play {
void Agent::go(glm::dvec3 p,Intent mode) {
    if (intent!=mode || glm::distance(target,p)>.6) {
        route={};
        next=0;
        retry=0;
        target=p;
    }
    intent=mode;
}
std::string Agent::save() const {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    auto vec=[&](glm::dvec3 v) { out << ' ' << v.x << ' ' << v.y << ' ' << v.z; };
    out << std::setprecision(17) << "AGENT1 " << id << ' ' << int(intent);
    vec(feet); vec(target); vec(facing);
    out << ' ' << speed << ' ' << sight << ' ' << hearing << ' ' << memory << ' ' << nextPatrol << ' ' << patrol.size();
    for (auto v:patrol) vec(v);
    return out.str();
}
Agent Agent::load(std::string_view text) {
    std::istringstream in{std::string(text)};
    in.imbue(std::locale::classic());
    Agent a;
    std::string header;
    int mode{};
    size_t count{};
    auto invalid=[](){ throw std::invalid_argument("Invalid agent"); };
    auto vec=[&](glm::dvec3& v) {
        if (!(in>>v.x>>v.y>>v.z) || !std::isfinite(glm::length(v))) invalid();
    };
    if (!(in>>header>>a.id>>mode) || header!="AGENT1" || mode<0 || mode>int(Intent::Search)) invalid();
    a.intent=Intent(mode);
    vec(a.feet); vec(a.target); vec(a.facing);
    if (!(in>>a.speed>>a.sight>>a.hearing>>a.memory>>a.nextPatrol>>count) || count>4096 ||
        a.nextPatrol>=std::max(size_t(1),count) || !(a.speed>=0 && a.sight>=0 && a.hearing>=0)) invalid();
    a.patrol.resize(count);
    for(auto& p:a.patrol)vec(p);
    in>>std::ws;
    if (!in.eof()) invalid();
    return a;
}

Behaviour sequence(std::vector<Behaviour> children) {
    return [list=std::move(children)](Agent& a,const Senses& s) {
        for (auto& child:list) if (auto r=child(a,s); r!=Result::Success) return r;
        return Result::Success;
    };
}
Behaviour selector(std::vector<Behaviour> children) {
    return [list=std::move(children)](Agent& a,const Senses& s) {
        for (auto& child:list) if (auto r=child(a,s); r!=Result::Failure) return r;
        return Result::Failure;
    };
}
Behaviour guard() {
    return selector({
        sequence({
            [](Agent& a,const Senses& s) {
                if (!s.player) return Result::Failure;
                const auto d=*s.player-a.feet;
                if (glm::length(d)>a.sight || glm::dot(a.facing,d)<.35*glm::length(d)) return Result::Failure;
                const glm::dvec3 eyes{0,1.5,0};
                return !s.visible || s.visible(a.feet+eyes,*s.player+eyes) ? Result::Success : Result::Failure;
            },
            [](Agent& a,const Senses& s) {
                a.go(*s.player,Intent::Pursue);
                a.memory=3;
                return Result::Running;
            }
        }),
        [](Agent& a,const Senses& s) {
            if (a.intent==Intent::Pursue && a.memory>0) return Result::Running;
            for (auto i=s.sounds.rbegin();i!=s.sounds.rend();++i) {
                if (i->source && i->source==a.id) continue;
                if (glm::distance(i->position,a.feet)<=a.hearing*i->audible) {
                    a.go(i->position,Intent::Investigate);
                    return Result::Running;
                }
            }
            if (a.intent==Intent::Pursue) a.go(a.target,Intent::Investigate);
            if (a.intent==Intent::Search && a.memory<=0) a.intent=Intent::Idle;
            return a.intent==Intent::Idle ? Result::Failure : Result::Running;
        },
        [](Agent& a,const Senses&) {
            if (a.patrol.empty()) return Result::Failure;
            a.go(a.patrol.at(a.nextPatrol),Intent::Patrol);
            return Result::Running;
        }
    });
}
size_t Crowd::tick(std::span<Agent> agents,Town& town,const Senses& senses,double dt,size_t budget) {
    if (!(dt>=0 && dt<=1)) throw std::invalid_argument("Crowd time step");
    if (agents.empty()) return 0;
    size_t used=0;
    for (size_t i=0;i<agents.size();++i) {
        auto& a=agents[(cursor_+i)%agents.size()];
        a.memory=std::max(0.,a.memory-dt);
        a.retry=std::max(0.,a.retry-dt);
        if (decide) decide(a,senses);
        if (a.intent==Intent::Idle || a.intent==Intent::Search) continue;
        if (a.route.revision!=town.revision() || (!a.route && a.retry<=0)) {
            if (used>=budget) continue;
            ++used;
            a.route=town.route(a.feet,a.target,true,senses.obstacles);
            a.retry=.5;
            a.next=0;
        }
        if (!a.route) continue;
        double travel=dt*a.speed;
        while (a.next<a.route.steps.size()) {
            const auto& step=a.route.steps[a.next];
            auto d=step.position-a.feet;
            double len=glm::length(d);
            if (step.gate && len<1.6) {
                const auto* door=town.find(step.gate);
                if (!door || door->state.locked) { a.route={}; break; }
                if (!door->state.open) { town.act(step.gate,Action::Open,nullptr,0,1,a.id); break; }
            }
            bool blocked=false;
            for (auto& o:senses.obstacles) {
                auto t=std::clamp(glm::dot(o.center-a.feet,d)/std::max(1e-9,len*len),0.,1.);
                if (glm::distance(o.center,a.feet+t*d)<o.radius) { blocked=true; break; }
            }
            if (blocked) { a.route={}; a.retry=0; break; }
            if (len>1e-6) {
                auto flat=glm::dvec3(d.x,0,d.z);
                if (glm::length(flat)>1e-5) a.facing=glm::normalize(flat);
                const auto move=std::min(travel,step.gate?std::max(0.,len-1.4):len);
                const auto amount=step.gate && len<1.6?std::min(len,travel):move;
                a.feet+=d*(amount/len);
                travel-=amount;
                if (amount<len) break;
            }
            ++a.next;
        }
        if (a.route && a.next==a.route.steps.size() && a.intent!=Intent::Pursue) {
            if (a.intent==Intent::Patrol && !a.patrol.empty()) {
                a.nextPatrol=(a.nextPatrol+1)%a.patrol.size();
                a.intent=Intent::Idle;
            } else {
                a.go(a.feet,Intent::Search);
                a.memory=2;
            }
        }
    }
    cursor_=(cursor_+std::max(size_t(1),used))%agents.size();
    return used;
}

bool Grip::holding() const {
    auto w=world_.lock();
    return w && id_!=physics::Id::None && w->contains(id_);
}
bool Grip::grab(WorldRuntime& w,glm::dvec3 eye,glm::dvec3 dir,double reach) {
    if (holding() || !(glm::length(dir)>0 && reach>0 && reach<=10)) return false;
    auto p=w.physics();
    auto h=p->cast(w.local(eye),w.local(eye+glm::normalize(dir)*reach));
    if (!h || h.body==physics::Id::None) return false;
    auto body=p->get(h.body);
    if (body.motion!=physics::Motion::Free) return false;
    world_=p;
    id_=h.body;
    rotation_=body.rotation;
    return true;
}
bool Grip::pull(WorldRuntime& w,glm::dvec3 target,float force) {
    if (!holding() || world_.lock()!=w.physics() || !(force>0 && std::isfinite(force))) return false;
    auto pos=w.local(target);
    if (!(glm::distance(w.physics()->get(id_).position,pos)<5)) { drop(); return false; }
    w.physics()->hold(id_,{pos,rotation_},force);
    return true;
}
void Grip::drop() {
    if (holding()) world_.lock()->drop(id_);
    id_=physics::Id::None;
    world_.reset();
}

void Profiler::record(FrameSample f) {
    frames_[next_]=f;
    next_=(next_+1)%frames_.size();
    count_=std::min(count_+1,frames_.size());
}
bool Profiler::complete(const FrameSample& r) {
    if(!r.submission)return false;
    for(size_t i=0;i<count_;++i){
        auto& f=frames_[(next_+frames_.size()-1-i)%frames_.size()];
        if(f.submission!=r.submission||f.generation!=r.generation)continue;
        if(f.resolved)return false;
        f.resolved=true;
        f.timed=r.timed;
        f.counted=r.counted;
        f.presented=r.presented;
        f.gpu=r.gpu;
        f.draws=r.draws;
        f.triangles=r.triangles;
        f.wait=r.wait;
        f.acquire=r.acquire;
        f.record=r.record;
        f.submit=r.submit;
        f.present=r.present;
        f.external=r.external;
        return true;
    }
    return false;
}
const FrameSample& Profiler::latest(size_t ago) const {
    if (ago>=count_) throw std::out_of_range("Frame not recorded");
    return frames_[(next_+frames_.size()-1-ago)%frames_.size()];
}
double Profiler::percentile(double p) const {
    if (!count_ || !(p>=0 && p<=1)) return 0;
    std::array<double,240> ms{};
    for(size_t i=0;i<count_;++i)ms[i]=frames_[i].milliseconds;
    const size_t k=size_t(std::max(1.,std::ceil(p*count_)))-1;
    std::nth_element(ms.begin(),ms.begin()+k,ms.begin()+count_);
    return ms[k];
}
static std::string writeProfile(const Profiler& profiler,bool detailed) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out<<"frame_ms,simulation_ms,render_ms,upload_ms,tiles,queued,gpu_bytes,bodies,physics_ms,gpu_ms,draws,scene_triangles";
    if(detailed)out<<",version,submission,generation,resolved,timed,counted,presented,fence_ms,acquire_ms,record_ms,submit_ms,present_ms,external";
    out<<'\n';
    for(size_t i=profiler.size();i;--i) {
        const auto& f=profiler.latest(i-1);
        out<<f.milliseconds<<','<<f.simulation<<','<<f.render<<','<<f.upload<<','<<f.resident<<','
           <<f.queued<<','<<f.gpuBytes<<','<<f.bodies<<','<<f.physics<<',';
        if(!f.submission||f.timed)out<<f.gpu;
        out<<',';
        if(!f.submission||f.counted)out<<f.draws<<','<<f.triangles;
        else out<<',';
        if(detailed){
            out<<",2,"<<f.submission<<','<<f.generation<<','<<f.resolved<<','<<f.timed<<','<<f.counted;
            if(f.resolved){
                out<<','<<f.presented<<','<<f.wait<<',';
                if(!f.external)out<<f.acquire;
                out<<','<<f.record<<','<<f.submit<<',';
                if(!f.external)out<<f.present;
                out<<','<<f.external;
            }else out<<",,,,,,,";
        }
        out<<'\n';
    }
    return out.str();
}
std::string Profiler::csv() const {return writeProfile(*this,false);}
std::string Profiler::detailedCsv() const {return writeProfile(*this,true);}
} // namespace be::play
