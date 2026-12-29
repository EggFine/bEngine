#include "Runtime/Session.hpp"
#include <algorithm>
#include <iomanip>
#include <locale>
#include <sstream>

namespace be::play {
namespace {
constexpr auto Timeout=std::chrono::seconds(15);
constexpr auto Civilian=Id(1)<<63;
template<class S> bool done(S& s) {if(s.fail()) return false; s>>std::ws;return s.eof();}
bool parse(const std::string& data,Input& cmd,uint64_t& sequence) {
    std::istringstream in(data);
    in.imbue(std::locale::classic());
    std::string tag;
    int op{};
    in>>tag>>sequence>>cmd.move.x>>cmd.move.y>>cmd.feature>>op;
    if(!done(in) || tag!="BEI1" || !(glm::length(cmd.move)<=1.001f) || op<0 || op>int(Action::Store)) return false;
    cmd.action=Action(op);
    return true;
}
std::string write(const Snapshot& state) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out<<std::setprecision(17)<<"BES1 "<<state.tick<<' '<<state.self<<' '<<state.ack<<' '<<state.players.size()<<' '<<state.edits.size();
    for(auto& p:state.players) out<<' '<<p.id<<' '<<p.feet.x<<' '<<p.feet.y<<' '<<p.feet.z<<' '<<p.items;
    for(auto& [id,f]:state.edits) out<<' '<<id<<' '<<f.open<<' '<<f.locked<<' '<<f.broken<<' '<<f.items;
    return out.str();
}
bool read(const std::string& bytes,Snapshot& result) {
    std::istringstream in(bytes);
    in.imbue(std::locale::classic());
    std::string tag;
    size_t count{},features{};
    if(!(in>>tag>>result.tick>>result.self>>result.ack>>count>>features) || tag!="BES1" ||
       !result.self || result.tick>=10000000000000ull || count>256 || features>8192) return false;
    result.players.resize(count);
    for(auto& p:result.players) {
        if(!(in>>p.id>>p.feet.x>>p.feet.y>>p.feet.z>>p.items) || !p.id || p.items<0 || p.items>99 ||
            !(glm::length(p.feet)<1e8)) return false;
    }
    for(size_t i=0;i<features;++i) {
        Id id{};
        State s;
        if(!(in>>id>>s.open>>s.locked>>s.broken>>s.items) || !id || s.items<0 || s.items>65535) return false;
        result.edits[id]=s;
    }
    return done(in) && result.find(result.self);
}
}
const Player* Snapshot::find(Id id) const {
    auto it=std::ranges::find(players,id,&Player::id);
    return it==players.end()?nullptr:&*it;
}
struct Server::Impl {
    struct Peer {
        std::unique_ptr<net::Channel> wire;
        Id id{};
        uint64_t ack{},last{},lastUse{};
        glm::vec2 move{};
        int pawn{};
        inventory::Item hand;
        glm::dvec3 feet{};
    };
    WorldRuntime& world;
    ServerOptions options;
    net::Channel listener;
    std::vector<Peer> peers;
    std::vector<glm::dvec3> observers;
    Population sim;
    Id next=1;
    size_t refused{};
    Impl(WorldRuntime& w,ServerOptions o):world(w),options(o) {
        if(!o.capacity || o.capacity>64 || !(o.radius>0 && o.radius<=512) || !w.ready(worldChunk(o.spawn)))
            throw std::invalid_argument("Invalid server region");
        if(!listener.listen(o.port,int(o.capacity),o.local)) throw std::runtime_error("Could not listen");
    }
    ~Impl(){for(auto& p:peers) world.motor().removeAgent(p.pawn);}
    void join() {
        for(unsigned n=0;n<8;++n) {
            auto wire=listener.accept();
            if(!wire)break;
            if(peers.size()>=options.capacity){++refused;continue;}
            Peer p;
            p.wire=std::move(wire);
            p.id=next++;
            p.feet=options.spawn;
            p.pawn=world.motor().addAgent(world.local(p.feet));
            peers.push_back(std::move(p));
        }
    }
    bool use(Peer& p,const Input& cmd) {
        if(p.lastUse && sim.time.tick+1-p.lastUse<4) return false;
        const auto* f=world.town().find(cmd.feature);
        if(!f) return false;
        auto eyes=p.feet+glm::dvec3(0,1.55,0);
        double reach=glm::distance(eyes,f->center);
        if(reach>3.3) return false;
        auto h=world.physics()->cast(world.local(eyes),world.local(f->center),0,physics::SeeObstacles);
        if(h && reach*(1-h.fraction)>glm::length(f->half)+.08) return false;
        p.lastUse=sim.time.tick+1;
        return world.town().act(cmd.feature,cmd.action,&p.hand,0,99,Civilian|p.id);
    }
    void input(Peer& p) {
        p.wire->poll(192,Timeout);
        for(int n=0;n<16;++n) {
            auto packet=p.wire->receive();
            if(!packet)break;
            uint64_t seq{};
            Input cmd;
            if(!parse(*packet,cmd,seq) || seq<=p.ack) {++refused;continue;}
            p.ack=seq;
            p.last=sim.time.tick;
            p.move=cmd.move;
            if(cmd.feature && !use(p,cmd)) ++refused;
        }
        if(p.wire->closed()) return;
        if(sim.time.tick-p.last>8) p.move={};
        auto velocity=p.move*4.5f;
        auto destination=p.feet+glm::dvec3(velocity.x,0,velocity.y)*.25;
        if(glm::distance(destination,options.spawn)>options.radius || !world.ready(worldChunk(destination))) velocity={};
        auto& motor=world.motor();
        motor.moveAgent(p.pawn,Clock::Step,velocity,glm::length(velocity)>0?std::atan2(velocity.x,-velocity.y):0);
        p.feet=world.absolute(motor.agent(p.pawn).feet);
        if(!(glm::distance(options.spawn,p.feet)<options.radius+2) || !world.ready(worldChunk(p.feet))) {
            motor.removeAgent(p.pawn);
            p.feet=options.spawn;
            p.pawn=motor.addAgent(world.local(p.feet));
        }
    }
    void broadcast() {
        if (peers.empty()) return;
        auto& town=world.town();
        // A snapshot contains every mutation in the viewer's interest area,
        // including previous saves. Static procedural defaults cost no bytes.
        std::vector<std::pair<glm::dvec3,std::pair<Id,State>>> edits;
        for(auto& [key,d]:town.districts()) {
            if(d->features.empty())continue;
            for(auto& [id,state]:town.snapshot(d->chunk)) if(auto* f=town.find(id)) edits.push_back({f->center,{id,state}});
        }
        for(auto& p:peers) {
            Snapshot s;
            s.tick=sim.time.tick;s.self=p.id;s.ack=p.ack;
            const auto near=[&](glm::dvec3 v){return glm::distance(p.feet,v)<80;};
            for(auto& other:peers) if(near(other.feet)) s.players.push_back({other.id,other.feet,other.hand.count});
            for(auto& c:sim.people) {
                if(s.players.size()>=256) break;
                if(near(c.actor.feet)) s.players.push_back({Civilian|c.actor.id,c.actor.feet,0});
            }
            for(auto& [point,change]:edits) if(near(point) && s.edits.size()<8192) s.edits.insert(change);
            p.wire->send(write(s));
            p.wire->flush();
        }
    }
    void step() {
        join();
        observers.clear();
        for(auto& p:peers) {
            input(p);
            if(p.wire->closed()) world.motor().removeAgent(p.pawn);
            else observers.push_back(p.feet);
        }
        std::erase_if(peers,[](auto& p){return p.wire->closed();});
        auto sounds=world.town().events();
        sim.step(world.town(),observers,sounds);
        world.update(options.spawn,Clock::Step);
        if(sim.time.tick%3==0) broadcast();
    }
};
Server::Server(WorldRuntime& world,ServerOptions o):impl_(std::make_unique<Impl>(world,o)) {}
Server::~Server()=default;
unsigned short Server::port() const{return impl_->listener.port();}
size_t Server::players() const{return impl_->peers.size();}
size_t Server::refused() const{return impl_->refused;}
Population& Server::population(){return impl_->sim;}
void Server::tick(){impl_->step();}
bool Client::connect(const std::string& ip,unsigned short port) {
    close();
    sequence_=0;previous_={};current_={};
    return wire_.connect(ip,port);
}
void Client::send(Input cmd) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out<<"BEI1 "<<++sequence_<<' '<<cmd.move.x<<' '<<cmd.move.y<<' '<<cmd.feature<<' '<<int(cmd.action);
    wire_.send(out.str());
    wire_.flush();
}
bool Client::poll() {
    bool changed=false;
    wire_.poll(512*1024,Timeout);
    while(auto bytes=wire_.receive()) {
        Snapshot next;
        if(!read(*bytes,next) || next.ack>sequence_ || (current_.self && next.self!=current_.self)) {close();break;}
        if(next.tick<=current_.tick)continue;
        previous_=std::move(current_);
        current_=std::move(next);
        changed=true;
    }
    return changed;
}
std::optional<Player> Client::sample(Id id,double alpha) const {
    auto* p=current_.find(id);
    if(!p) return {};
    auto result=*p;
    if(auto* a=previous_.find(id);a && glm::distance(a->feet,p->feet)<5)
        result.feet=glm::mix(a->feet,p->feet,std::clamp(alpha,0.,1.));
    return result;
}
void Client::apply(Town& town) const {
    for(auto& [id,state]:current_.edits) if(town.find(id)) town.restore(id,state);
}
} // namespace be::play
