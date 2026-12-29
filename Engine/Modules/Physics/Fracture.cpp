#include "Modules/Physics/Fracture.hpp"
#include "Modules/Physics/Scene.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <iterator>
#include <numeric>
#include <optional>
#include <utility>
#include <stdexcept>
#include <string_view>
#include <tuple>

namespace be::physics {
namespace {
using glm::vec3;
using Cells=std::vector<uint16_t>;
constexpr size_t MaxCells=1024;
bool finite(vec3 v){return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z);}
bool positive(float v){return std::isfinite(v)&&v>0;}
void require(bool test,const char* why){if(!test)throw std::invalid_argument(why);}
vec3 at(const Pose& pose,vec3 p){return pose.position+pose.rotation*p;}
Pose local(const Pose& base,const Pose& p){
    const auto back=glm::conjugate(base.rotation);
    return {back*(p.position-base.position),back*p.rotation};
}
// Stable representatives, independent of the order in which contacts arrived.
struct Islands {
    Cells parent;
    explicit Islands(size_t n):parent(n+1){std::iota(parent.begin(),parent.end(),uint16_t(0));}
    uint16_t root(uint16_t i){
        while(parent[i]!=i){parent[i]=parent[parent[i]];i=parent[i];}
        return i;
    }
    void join(uint16_t a,uint16_t b){
        a=root(a);b=root(b);
        parent[std::max(a,b)]=std::min(a,b);
    }
};
}
void WallSpec::preset(WallMaterial type){
    switch(type){
        case WallMaterial::Classic:density=900;strength=100;anchorStrength=35;fatigue={};break;
        case WallMaterial::Brick:density=1400;strength=100;anchorStrength=45;fatigue={.4f,.55f,1.2f};break;
        case WallMaterial::Wood:density=620;strength=78;anchorStrength=36;fatigue={.3f,.4f,1.6f};break;
        default:throw std::invalid_argument("Invalid wall material");
    }
    material=type;
    secondary=type!=WallMaterial::Classic;
}
glm::vec3 WallSpec::cellSize() const {
    require(columns>=2&&rows&&unsigned(columns)*rows<=MaxCells,"Invalid partition grid");
    return size/vec3(columns,rows,1);
}
glm::vec3 WallSpec::debrisSize() const {
    // Flush side faces wedge between neighbours on oblique impacts. Only
    // remove the mortar from released blocks. Keep thickness and grid pitch.
    const auto pitch=cellSize();
    return pitch-glm::min(vec3(.02f,.02f,0),.05f*pitch);
}
glm::vec3 WallSpec::cellCentre(uint16_t i) const {
    require(i<unsigned(columns)*rows,"Invalid wall cell");
    return cellSize()*vec3(float(i%columns)+.5f-.5f*columns,float(i/columns)+.5f,0);
}
struct BreakableWall::Impl final : Tenant {
    struct Group {Cells cells;vec3 centre;Id body=Id::None;};
    World& world;
    Scene& scene;
    WallSpec spec;
    vec3 unit;
    Shape brick,fragment;
    std::vector<vec3> centres;
    uint16_t count{};
    std::vector<Bond> bonds;
    std::vector<bool> cut,attached;
    Group fixed;
    std::vector<Group> debris;
    std::vector<Fracture> events;
    uint64_t serial{},revision{};
    std::vector<WallBlow> queued;
    std::vector<Id> members;
    std::vector<PendingSplit> pending;
    // Report a wait once per reason, rather than every sleeping step.
    struct Delay { size_t slots{};std::string_view reason; };
    std::map<uint16_t,Delay> waiting;

    vec3 centre(uint16_t i) const {return centres[i];}
    vec3 average(const Cells& cells) const {
        vec3 sum{};
        for(auto i:cells)sum+=centre(i);
        return sum/float(cells.size());
    }
    unsigned anchors() const {
        return unsigned(!cut[cut.size()-2])+unsigned(!cut.back());
    }
    Islands connected(const std::vector<bool>& broken) const {
        Islands graph(count);
        for(size_t i=0;i<bonds.size();++i)if(!broken[i]){
            const auto& b=bonds[i];
            graph.join(b.a,b.b==Foundation?count:b.b);
        }
        return graph;
    }
    Body collider(const Group& group,bool standing) const {
        Body b;
        if(standing&&group.cells.size()==count)b.shape=Shape::box(.5f*spec.size);
        else {
            std::vector<Shape::Part> parts;
            parts.reserve(group.cells.size());
            for(auto i:group.cells)parts.push_back({standing?brick:fragment,centre(i)-group.centre});
            b.shape=Shape::compound(parts);
        }
        b.position=at(spec.base,group.centre);
        b.rotation=spec.base.rotation;
        b.motion=standing?Motion::Fixed:Motion::Free;
        b.material=spec.material==WallMaterial::Wood?materials::wood:materials::stone;
        b.mass=spec.density*unit.x*unit.y*unit.z*float(group.cells.size());
        b.tag=spec.key.building;
        return b;
    }
    Id add(const Body& b){
        const auto id=world.add(b);
        Access::reserveForOwner(world,id,*this);
        return id;
    }
    void remove(Id id){if(id!=Id::None&&world.contains(id))world.remove(id);}
    void clear(){
        for(auto id:members)remove(id);
        remove(fixed.body);
        for(const auto& g:debris)remove(g.body);
    }
    bool supported(const MemberSpec& m) const {
        for(auto i:m.cells)if(attached[i])return true;
        for(auto i:m.parents)if(world.get(members[i]).motion==Motion::Fixed)return true;
        return false;
    }
    void addMembers(const WallState& state){
        require(state.members.empty()||state.members.size()==spec.members.size(),"Incompatible saved structure");
        members.reserve(spec.members.size());
        for(const auto& m:spec.members){
            require(m.kind>=MemberKind::Beam&&m.kind<=MemberKind::Slab&&m.tag&&positive(m.mass)&&finite(m.centre)&&finite(m.size)&&
                    glm::all(glm::greaterThanEqual(m.size,vec3(.01f)))&&(!m.cells.empty()||!m.parents.empty()),
                    "Invalid structural member");
            for(auto i:m.cells)require(i<count,"Invalid support cell");
            for(auto i:m.parents)require(i<members.size(),"Supports must precede their dependents");
            for(auto id:members)require(world.get(id).tag!=m.tag,"Duplicate structural tag");
            Body b;
            b.shape=Shape::box(.5f*m.size);b.mass=m.mass;b.tag=m.tag;
            b.material=m.kind==MemberKind::Beam?materials::metal:materials::stone;
            b.rotation=spec.base.rotation;b.position=at(spec.base,m.centre);
            b.motion=supported(m)?Motion::Fixed:Motion::Free;
            if(!state.members.empty()){
                const auto& saved=state.members[members.size()];
                require(saved.tag==m.tag&&saved.released==(b.motion==Motion::Free)&&finite(saved.pose.position)&&
                        positive(glm::length(saved.pose.rotation))&&finite(saved.velocity)&&finite(saved.spin),
                        "Invalid saved structural member");
                if(saved.released){
                    b.position=at(spec.base,saved.pose.position);
                    b.rotation=spec.base.rotation*saved.pose.rotation;
                    b.velocity=spec.base.rotation*saved.velocity;b.spin=spec.base.rotation*saved.spin;
                    b.asleep=saved.asleep;
                }
            }
            members.push_back(add(b));
        }
    }
    void releaseMembers(Fracture& e){
        for(size_t i=0;i<members.size();++i){
            if(world.get(members[i]).motion!=Motion::Fixed||supported(spec.members[i]))continue;
            // No replacement, allocation of a solver slot, or launch impulse.
            world.setMotion(members[i],Motion::Free);
            e.released.push_back(spec.members[i].tag);
        }
    }

    Impl(World& w,WallSpec config,const WallState& state)
        :world(w),scene(Access::scene(w)),spec(std::move(config)),serial(state.serial),queued(state.queued){
        const auto& s=spec;
        unit=s.cellSize();
        count=uint16_t(unsigned(s.columns)*s.rows);
        require(finite(s.size)&&glm::all(glm::greaterThanEqual(unit,vec3(.01f)))&&
                positive(s.density)&&positive(s.strength)&&positive(s.anchorStrength)&&
                finite(s.base.position)&&positive(glm::length(s.base.rotation)),"Invalid partition measurements");
        require(s.fatigue.onset>=0&&s.fatigue.onset<1&&s.fatigue.rate>=0&&std::isfinite(s.fatigue.rate)&&
                positive(s.fatigue.exponent)&&s.splitsPerStep>0&&s.members.size()<=1024&&
                s.material>=WallMaterial::Classic&&s.material<=WallMaterial::Wood,"Invalid wall fracture settings");
        spec.base.rotation=glm::normalize(s.base.rotation);
        brick=Shape::box(.5f*unit);
        fragment=Shape::box(.5f*spec.debrisSize());
        centres.reserve(count);
        for(uint16_t i=0;i<count;++i){
            centres.push_back(spec.cellCentre(i));
            if((i+1)%s.columns)bonds.push_back({i,uint16_t(i+1),s.strength});
            if(i+s.columns<count)bonds.push_back({i,uint16_t(i+s.columns),s.strength});
        }
        for(auto i:{uint16_t(0),uint16_t(s.columns-1)})bonds.push_back({i,Foundation,s.anchorStrength});
        for(auto [i,value]:state.strengths){
            require(i<bonds.size()&&positive(value),"Invalid saved strength");
            bonds[i].strength=value;
        }
        cut.resize(bonds.size());
        for(auto i:state.broken){
            require(i<cut.size()&&!cut[i],"Invalid saved bond");
            cut[i]=true;
            bonds[i].damage=1;
        }
        for(auto [i,v]:state.damage){
            require(i<bonds.size()&&bonds[i].damage==0&&v>0&&v<1,"Invalid saved damage");
            bonds[i].damage=v;
        }
        auto graph=connected(cut);
        const auto ground=graph.root(count);
        attached.resize(count);
        fixed.centre={0,.5f*s.size.y,0};
        for(uint16_t i=0;i<count;++i)if(graph.root(i)==ground){
            fixed.cells.push_back(i);
            attached[i]=true;
        }
        // A snapshot may combine small disconnected islands, but it may
        // neither duplicate a piece nor split a surviving connection.
        std::vector<bool> used=attached;
        std::map<uint16_t,size_t> owners;
        require(state.debris.size()<=s.maxDebris,"Saved wall exceeds the debris budget");
        for(const auto& d:state.debris){
            require(!d.cells.empty()&&finite(d.pose.position)&&positive(glm::length(d.pose.rotation))&&
                    finite(d.velocity)&&finite(d.spin),"Invalid saved fragment");
            for(auto i:d.cells){
                require(i<count&&!used[i],"Invalid saved wall piece");
                used[i]=true;
                require(owners.emplace(graph.root(i),debris.size()).first->second==debris.size(),"Split saved island");
            }
            debris.push_back({d.cells,average(d.cells)});
            std::ranges::sort(debris.back().cells);
        }
        require(std::ranges::find(used,false)==used.end(),"Missing saved wall piece");
        for(const auto& p:state.pending){
            const auto* group=findGroup(p.source);
            require(group&&group->cells.front()==p.source&&valid(*group,p.bonds)&&
                    std::ranges::is_sorted(p.bonds)&&std::ranges::adjacent_find(p.bonds)==p.bonds.end()&&
                    std::ranges::find(pending,p.source,&PendingSplit::source)==pending.end(),"Invalid deferred split");
            pending.push_back(p);
        }
        uint64_t last{};
        for(const auto& b:queued){
            require(b.serial>last&&b.serial<=serial&&accepts(b.point)&&positive(glm::length(b.impulse)),"Invalid pending impact");
            last=b.serial;
        }
        try{
            if(!fixed.cells.empty())fixed.body=add(collider(fixed,true));
            for(size_t i=0;i<debris.size();++i){
                const auto& saved=state.debris[i];
                auto b=collider(debris[i],false);
                b.position=at(spec.base,saved.pose.position);
                b.rotation=spec.base.rotation*saved.pose.rotation;
                b.velocity=spec.base.rotation*saved.velocity;
                b.spin=spec.base.rotation*saved.spin;
                b.asleep=saved.asleep;
                debris[i].body=add(b);
            }
            addMembers(state);
            scene.tenants.push_back(this);
        }catch(...){clear();throw;}
    }
    ~Impl(){std::erase(scene.tenants,static_cast<Tenant*>(this));clear();}
    uint16_t struck(vec3 p) const {
        const auto x=std::clamp(int((p.x+.5f*spec.size.x)/unit.x),0,int(spec.columns)-1);
        const auto y=std::clamp(int(p.y/unit.y),0,int(spec.rows)-1);
        return uint16_t(y*spec.columns+x);
    }
    bool accepts(vec3 p) const {
        if(!finite(p)||std::abs(p.z)>.5f*unit.z+.01f||std::abs(p.x)>.5f*spec.size.x||p.y<0||p.y>spec.size.y)return false;
        return attached[struck(p)];
    }
    bool hit(uint64_t id,vec3 point,vec3 impulse){
        require(id&&finite(point)&&positive(glm::length(impulse)),"Invalid wall impact");
        const auto back=glm::conjugate(spec.base.rotation);
        const auto p=back*(point-spec.base.position);
        if(id<=serial||!accepts(p))return false;
        queued.push_back({id,p,back*impulse});
        serial=id;
        return true;
    }
    vec3 localPoint(const Impact& c) const {return glm::conjugate(spec.base.rotation)*(c.point-spec.base.position);}
    // Only new impacts are counted, never the sustained reaction of a prop
    // at rest. Independent blows in a step contribute independently.
    void load(const Group& group,vec3 point,float impulse,std::span<float> delta) const {
        if(!(impulse>0))return;
        const auto& law=spec.fatigue;
        std::array<float,MaxCells> stress;
        if(group.cells.size()!=count)std::fill_n(stress.begin(),count,0.f);
        for(auto i:group.cells){
            const auto d=glm::vec2((centre(i)-point)/unit);
            stress[i]=impulse/(1+4*glm::dot(d,d));
        }
        for(size_t i=0;i<bonds.size();++i){
            const auto& b=bonds[i];
            if(cut[i])continue;
            const float value=std::max(stress[b.a],b.b==Foundation?0.f:stress[b.b]);
            if(value>=b.strength)delta[i]=1;
            else if(law.rate>0&&value>law.onset*b.strength)
                delta[i]+=law.rate*std::pow((value/b.strength-law.onset)/(1-law.onset),law.exponent);
        }
    }
    void changes(std::span<const float> delta,Fracture& e) const {
        for(uint16_t i=0;i<bonds.size();++i)if(delta[i]>0){
            if(bonds[i].damage+delta[i]>=1)e.broken.push_back(i);
            else e.damaged.push_back(i);
        }
    }
    void record(Fracture e,uint64_t step){
        e.step=step;e.wall=spec.key;
        e.anchors=anchors();e.supported=unsigned(fixed.cells.size());e.pending=unsigned(pending.size());
        Access::fracture(world,e);
        events.push_back(std::move(e));
    }
    void commit(const Fracture& e,std::span<const float> delta){
        if(!e.damaged.empty()||!e.broken.empty())++revision;
        for(auto i:e.damaged)bonds[i].damage+=delta[i];
        for(auto i:e.broken){cut[i]=true;bonds[i].damage=1;}
    }
    const Group* findGroup(uint16_t cell) const {
        for(const auto& g:debris)if(std::ranges::binary_search(g.cells,cell))return &g;
        return nullptr;
    }
    bool valid(const Group& group,std::span<const uint16_t> seams) const {
        if(seams.empty()||seams.size()>bonds.size())return false;
        for(auto i:seams){
            if(i>=bonds.size()||cut[i])return false;
            const auto& b=bonds[i];
            if(!std::ranges::binary_search(group.cells,b.a)||!std::ranges::binary_search(group.cells,b.b))return false;
        }
        return true;
    }
    void enqueue(uint16_t source,std::span<const uint16_t> seams){
        auto it=std::ranges::find(pending,source,&PendingSplit::source);
        if(it==pending.end()){
            pending.push_back({source,{}});
            it=std::prev(pending.end());
        }
        auto& ids=it->bonds;
        ids.insert(ids.end(),seams.begin(),seams.end());
        std::ranges::sort(ids);
        ids.erase(std::unique(ids.begin(),ids.end()),ids.end());
    }
    // Moving groups have already received their contact response from Jolt.
    // Partition their post-solve velocity field, never replay that impulse.
    void fractureMoving(uint64_t step,std::span<float> delta){
        if(!spec.secondary||impacts.empty())return;
        for(const auto& g:debris){
            if(g.cells.size()<2)continue;
            std::optional<Pose> pose;
            for(const auto& c:impacts){
                if(c.a!=g.body&&c.b!=g.body)continue;
                if(c.speed<.75f)continue;
                if(!pose){
                    std::ranges::fill(delta,0.f);
                    const auto b=world.get(g.body);
                    pose=Pose{b.position,glm::conjugate(b.rotation)};
                }
                load(g,g.centre+pose->rotation*(c.point-pose->position),c.impulse,delta);
            }
            if(!pose)continue;
            Fracture e;
            e.source=g.cells.front();
            changes(delta,e);
            if(!e.broken.empty())enqueue(e.source,e.broken);
            if(!e.damaged.empty()){
                e.broken.clear();
                commit(e,delta);
                record(std::move(e),step);
            }
        }
    }
    std::string_view capacity(size_t extra) const {
        if(extra>spec.maxDebris-debris.size())return "Debris budget";
        if(extra>scene.system.GetMaxBodies()-scene.system.GetNumBodies())return "Physics body budget";
        return {};
    }
    std::string_view recook(const PendingSplit& job,Fracture& e){
        // More queued cuts can only increase this lower bound. Avoid
        // rebuilding the same island graph while there are no free slots.
        if(auto wait=waiting.find(job.source);wait!=waiting.end()&&wait->second.slots)
            if(auto reason=capacity(wait->second.slots);!reason.empty())return reason;
        const auto it=std::ranges::find_if(debris,[&](const Group& g){return g.cells.front()==job.source;});
        if(it==debris.end()||!valid(*it,job.bonds))throw std::logic_error("Stale fracture command");
        if(Access::restrained(world,it->body))return "Held or constrained";
        auto broken=cut;
        for(auto i:job.bonds)broken[i]=true;
        auto graph=connected(broken);
        std::map<uint16_t,Cells> pieces;
        for(auto cell:it->cells)pieces[graph.root(cell)].push_back(cell);
        if(pieces.size()==1){e.broken=job.bonds;return {};}
        const auto extra=pieces.size()-1;
        if(auto reason=capacity(extra);!reason.empty()){
            waiting[job.source].slots=extra;
            return reason;
        }
        const auto index=size_t(it-debris.begin());
        const auto old=world.get(it->body);
        std::vector<Group> children;
        std::vector<Body> bodies;
        for(const auto& [_,cells]:pieces){
            e.detached.push_back(cells);
            auto& g=children.emplace_back(Group{cells,average(cells)});
            auto b=collider(g,false);
            const auto arm=old.rotation*(g.centre-it->centre);
            b.position=old.position+arm;
            b.rotation=old.rotation;b.spin=old.spin;
            b.velocity=old.velocity+glm::cross(old.spin,arm);
            bodies.push_back(std::move(b));
        }
        e.broken=job.bonds;
        debris.reserve(debris.size()+extra);
        auto& parent=debris[index];
        try{
            for(size_t i=1;i<children.size();++i)children[i].body=add(bodies[i]);
            remove(parent.body);
            children.front().body=add(bodies.front());
        }catch(...){
            for(const auto& g:children)remove(g.body);
            if(!world.contains(parent.body))parent.body=add(old);
            throw;
        }
        parent=std::move(children.front());
        for(size_t i=1;i<children.size();++i)debris.push_back(std::move(children[i]));
        return {};
    }
    void drain(uint64_t step){
        // One visit per queued group, in stable FIFO order. Keep a blocked
        // collider intact and rotate it behind the others for the next step.
        const size_t n=std::min(pending.size(),size_t(spec.splitsPerStep));
        for(size_t i=0;i<n;++i){
            Fracture e;
            e.source=pending.front().source;
            auto reason=recook(pending.front(),e);
            if(reason.empty()){
                commit(e,{});
                waiting.erase(e.source);
                pending.erase(pending.begin());
            }else{
                std::rotate(pending.begin(),pending.begin()+1,pending.end());
                e.deferred=true;
                auto& delay=waiting[e.source];
                if(delay.reason==reason)continue;
                delay.reason=reason;
                e.error=reason;
            }
            record(std::move(e),step);
        }
        for(const auto& p:pending)if(!waiting.contains(p.source)){
            Fracture e;
            e.source=p.source;e.deferred=true;
            waiting[p.source].reason="Step budget";
            e.error=waiting[p.source].reason;
            record(std::move(e),step);
        }
    }
    bool fit(std::vector<Cells>& islands,bool remains,Fracture& result) const {
        // Account for level collision, walkers and the slot returned by the old wall.
        const size_t free=scene.system.GetMaxBodies()-scene.system.GetNumBodies();
        const size_t limit=std::min(free+size_t(!remains),size_t(spec.maxDebris)-debris.size());
        if(islands.size()<=limit)return true;
        if(!limit)return false;
        // Only join neighbours across an original edge. A compound spanning
        // intact masonry or an earlier hole would act like an invisible beam.
        Cells owner(count,Foundation);
        for(uint16_t i=0;i<islands.size();++i)for(auto cell:islands[i])owner[cell]=i;
        for(size_t remaining=islands.size();remaining>limit;--remaining){
            auto best=std::tuple(size_t(9),Foundation,Foundation);
            for(const auto& bond:bonds){
                if(bond.b==Foundation)continue;
                const auto [a,b]=std::minmax(owner[bond.a],owner[bond.b]);
                if(a==b||b==Foundation||islands[a].size()>4||islands[b].size()>4)continue;
                best=std::min(best,std::tuple(islands[a].size()+islands[b].size(),a,b));
            }
            const auto [size,a,b]=best;
            if(size>8)return false;
            for(auto cell:islands[b])owner[cell]=a;
            islands[a].insert(islands[a].end(),islands[b].begin(),islands[b].end());
            std::ranges::sort(islands[a]);
            islands[b].clear();
            ++result.merged;
        }
        std::erase_if(islands,[](const Cells& c){return c.empty();});
        return true;
    }
    void split(Fracture& result,const std::vector<bool>& broken){
        auto graph=connected(broken);
        const auto ground=graph.root(count);
        Group next{{},fixed.centre};
        std::map<uint16_t,Cells> loose;
        for(auto i:fixed.cells){
            const auto r=graph.root(i);
            if(r==ground)next.cells.push_back(i);
            else loose[r].push_back(i);
        }
        if(loose.empty())return;
        std::vector<Cells> islands;
        for(auto& [_,cells]:loose)islands.push_back(std::move(cells));
        if(!fit(islands,!next.cells.empty(),result)){
            result.error="Insufficient physics bodies or debris budget";
            result.broken.clear();
            result.merged=0;
            return;
        }
        std::vector<Group> moving;
        std::vector<Body> bodies;
        std::vector<Id> released(count,Id::None);
        for(const auto& c:islands){
            moving.push_back({c,average(c)});
            bodies.push_back(collider(moving.back(),false));
        }
        if(!next.cells.empty())bodies.push_back(collider(next,true));
        // Finish cooking shapes and check capacity before retiring the old
        // collider. Stage all but the last body, then reuse the old slot.
        debris.reserve(debris.size()+moving.size());
        const auto previous=world.get(fixed.body);
        try{
            for(size_t i=0;i+1<bodies.size();++i)moving[i].body=add(bodies[i]);
            remove(fixed.body);
            if(next.cells.empty())moving.back().body=add(bodies.back());
            else next.body=add(bodies.back());
        }catch(...){
            for(const auto& g:moving)remove(g.body);
            if(!world.contains(fixed.body))fixed.body=add(previous);
            throw;
        }
        const auto original=fixed.body;
        fixed=std::move(next);
        for(auto& g:moving){
            for(auto i:g.cells){attached[i]=false;released[i]=g.body;}
            debris.push_back(std::move(g));
        }
        result.detached=std::move(islands);
        // First reconcile solver contacts, then apply explicit external
        // impulses exactly once. Intact cells never kick distant fragments.
        for(const auto& c:impacts){
            const auto id=released[struck(localPoint(c))];
            if(id!=Id::None)Access::transfer(world,c,c.a==original?c.b:c.a,id);
        }
        for(const auto& hit:queued){
            const auto id=released[struck(hit.point)];
            if(id!=Id::None)world.push(id,spec.base.rotation*hit.impulse,at(spec.base,hit.point));
        }
    }
    void begin() override {events.clear();}
    void before(float,int) override {}
    void shift(vec3 by) override {spec.base.position+=by;}
    void fractureFixed(uint64_t step,std::span<float> delta){
        if(fixed.body==Id::None||(queued.empty()&&impacts.empty()))return;
        std::erase_if(impacts,[&](const Impact& c){
            if(c.a!=fixed.body&&c.b!=fixed.body)return true;
            const auto other=c.a==fixed.body?c.b:c.a;
            return std::ranges::find(debris,other,&Group::body)!=debris.end();
        });
        if(queued.empty()&&impacts.empty())return;
        std::ranges::fill(delta,0.f);
        for(const auto& hit:queued)load(fixed,hit.point,glm::length(hit.impulse),delta);
        for(const auto& c:impacts)if(c.speed>=.75f||spec.fatigue.rate==0)load(fixed,localPoint(c),c.impulse,delta);
        Fracture e;
        changes(delta,e);
        if(!e.broken.empty()){
            auto broken=cut;
            for(auto i:e.broken)broken[i]=true;
            split(e,broken);
            if(e.error.empty())releaseMembers(e);
            else e.damaged.clear();
        }
        if(!e.broken.empty()||!e.damaged.empty()||!e.error.empty()){
            commit(e,delta);
            record(std::move(e),step);
        }
        queued.clear();
    }
    void after(float,uint64_t step) override {
        if(queued.empty()&&impacts.empty()&&pending.empty())return;
        // At most two bonds per cell plus two anchors. Each affected group
        // resets this workspace before accumulating its own contacts.
        std::array<float,2*MaxCells+2> scratch;
        auto delta=std::span<float>(scratch).first(bonds.size());
        fractureMoving(step,delta);
        fractureFixed(step,delta);
        if(!pending.empty())drain(step);
    }
};
BreakableWall::BreakableWall(World& w,WallSpec s,const WallState& saved):impl(std::make_unique<Impl>(w,std::move(s),saved)){}
BreakableWall::~BreakableWall()=default;
const WallSpec& BreakableWall::spec() const{return impl->spec;}
vec3 BreakableWall::cellSize() const{return impl->unit;}
vec3 BreakableWall::centre(uint16_t cell) const{
    require(cell<impl->count,"Invalid wall cell");
    return at(spec().base,impl->centre(cell));
}
std::span<const Bond> BreakableWall::bonds() const{return impl->bonds;}
void BreakableWall::strength(uint16_t i,float value){
    require(i<impl->bonds.size()&&positive(value),"Invalid bond strength");
    impl->bonds[i].strength=value;
}
bool BreakableWall::hit(uint64_t id,vec3 point,vec3 impulse){return impl->hit(id,point,impulse);}
std::span<const Fracture> BreakableWall::events() const{return impl->events;}
Id BreakableWall::fixed() const{return impl->fixed.body;}
unsigned BreakableWall::anchors() const{return impl->anchors();}
unsigned BreakableWall::supported() const{return unsigned(impl->fixed.cells.size());}
unsigned BreakableWall::groups() const{return unsigned(impl->debris.size());}
Id BreakableWall::groupBody(unsigned i) const{return impl->debris.at(i).body;}
Id BreakableWall::memberBody(unsigned i) const{return impl->members.at(i);}
bool BreakableWall::attached(uint16_t cell) const{return impl->attached.at(cell);}
uint64_t BreakableWall::revision() const{return impl->revision;}
unsigned BreakableWall::pending() const{return unsigned(impl->pending.size());}
bool BreakableWall::separate(uint16_t cell,std::span<const uint16_t> seams){
    const auto* g=impl->findGroup(cell);
    if(!g||!impl->valid(*g,seams))return false;
    impl->enqueue(g->cells.front(),seams);
    return true;
}
std::vector<WallPiece> BreakableWall::pieces(bool interpolate) const {
    std::vector<WallPiece> out(impl->count);
    for(auto i:impl->fixed.cells)out[i]={i,fixed(),{centre(i),spec().base.rotation},true};
    for(const auto& g:impl->debris){
        Pose p;
        if(interpolate)p=impl->world.pose(g.body);
        else {const auto b=impl->world.get(g.body);p={b.position,b.rotation};}
        for(auto i:g.cells)out[i]={i,g.body,{p.position+p.rotation*(impl->centre(i)-g.centre),p.rotation},false};
    }
    return out;
}
WallState BreakableWall::save() const {
    WallState out;
    out.serial=impl->serial;out.queued=impl->queued;out.pending=impl->pending;
    for(uint16_t i=0;i<impl->cut.size();++i)if(impl->cut[i])out.broken.push_back(i);
    for(uint16_t i=0;i<impl->bonds.size();++i){
        const auto& b=impl->bonds[i];
        if(b.damage>0&&!impl->cut[i])out.damage.emplace_back(i,b.damage);
        if(b.strength!=(b.b==Foundation?spec().anchorStrength:spec().strength))out.strengths.emplace_back(i,b.strength);
    }
    const auto back=glm::conjugate(spec().base.rotation);
    for(auto id:impl->members){
        const auto b=impl->world.get(id);
        out.members.push_back({b.tag,local(spec().base,{b.position,b.rotation}),back*b.velocity,back*b.spin,b.motion==Motion::Free,b.asleep});
    }
    for(const auto& g:impl->debris){
        const auto b=impl->world.get(g.body);
        out.debris.push_back({g.cells,local(spec().base,{b.position,b.rotation}),back*b.velocity,back*b.spin,b.asleep});
    }
    return out;
}
} // namespace be::physics
