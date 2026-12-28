#include "Modules/Physics/Fracture.hpp"
#include "Modules/Physics/Scene.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <stdexcept>
#include <tuple>

namespace be::physics {
namespace {
using glm::vec3;
using Cells=std::vector<uint16_t>;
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
glm::vec3 WallSpec::cellSize() const {
    require(columns>=2&&rows&&unsigned(columns)*rows<=1024,"Invalid partition grid");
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
    uint64_t serial{};
    std::vector<WallBlow> queued;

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
        b.material=materials::stone;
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
        remove(fixed.body);
        for(const auto& g:debris)remove(g.body);
    }
    Impl(World& w,WallSpec s,const WallState& state):world(w),scene(Access::scene(w)),spec(s),serial(state.serial),queued(state.queued){
        unit=s.cellSize();
        count=uint16_t(unsigned(s.columns)*s.rows);
        require(finite(s.size)&&glm::all(glm::greaterThanEqual(unit,vec3(.01f)))&&
                positive(s.density)&&positive(s.strength)&&positive(s.anchorStrength)&&
                finite(s.base.position)&&positive(glm::length(s.base.rotation)),"Invalid partition measurements");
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
        }
        require(std::ranges::find(used,false)==used.end(),"Missing saved wall piece");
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
    // A hit transmits its greatest load to bonds of the struck cell. Use
    // distance in cell widths so strength does not depend on the grid scale.
    vec3 localPoint(const Impact& c) const {return glm::conjugate(spec.base.rotation)*(c.point-spec.base.position);}
    std::vector<float> loads() const {
        std::vector<float> stress(count);
        const auto load=[&](vec3 point,float impulse){
            for(auto i:fixed.cells){
                const auto delta=glm::vec2((centre(i)-point)/unit);
                stress[i]=std::max(stress[i],impulse/(1+4*glm::dot(delta,delta)));
            }
        };
        for(const auto& hit:queued)load(hit.point,glm::length(hit.impulse));
        for(const auto& hit:impacts)load(localPoint(hit),hit.impulse);
        return stress;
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
    void after(float,uint64_t step) override {
        if(fixed.body==Id::None||(queued.empty()&&impacts.empty()))return;
        std::erase_if(impacts,[&](const Impact& c){
            if(c.a!=fixed.body&&c.b!=fixed.body)return true;
            const auto other=c.a==fixed.body?c.b:c.a;
            return std::ranges::find(debris,other,&Group::body)!=debris.end();
        });
        if(queued.empty()&&impacts.empty())return;
        Fracture result;
        result.step=step;result.wall=spec.key;
        auto broken=cut;
        const auto stress=loads();
        for(uint16_t i=0;i<bonds.size();++i){
            const auto& b=bonds[i];
            if(cut[i]||!attached[b.a])continue;
            if(std::max(stress[b.a],b.b==Foundation?0.f:stress[b.b])>=b.strength){
                broken[i]=true;
                result.broken.push_back(i);
            }
        }
        if(!result.broken.empty()){
            split(result,broken);
            if(result.error.empty())cut.swap(broken);
            result.anchors=anchors();
            result.supported=unsigned(fixed.cells.size());
            events.push_back(std::move(result));
        }
        queued.clear();
    }
};
BreakableWall::BreakableWall(World& w,WallSpec s,const WallState& saved):impl(std::make_unique<Impl>(w,s,saved)){}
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
    out.serial=impl->serial;out.queued=impl->queued;
    for(uint16_t i=0;i<impl->cut.size();++i)if(impl->cut[i])out.broken.push_back(i);
    for(uint16_t i=0;i<impl->bonds.size();++i){
        const auto& b=impl->bonds[i];
        if(b.strength!=(b.b==Foundation?spec().anchorStrength:spec().strength))out.strengths.emplace_back(i,b.strength);
    }
    const auto back=glm::conjugate(spec().base.rotation);
    for(const auto& g:impl->debris){
        const auto b=impl->world.get(g.body);
        out.debris.push_back({g.cells,local(spec().base,{b.position,b.rotation}),back*b.velocity,back*b.spin,b.asleep});
    }
    return out;
}
} // namespace be::physics
