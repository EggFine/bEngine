#include "Runtime/Actors.hpp"
#include "Runtime/Animation.hpp"
#include "Runtime/Prefab.hpp"
#include "Core/File.hpp"
#include <chrono>
#include <iostream>
#include <thread>
#include <algorithm>

using namespace be;
using namespace be::play;
namespace fs=std::filesystem;
namespace {
void require(bool ok,const char* what) { if(!ok) throw std::runtime_error(what); }
struct Folder {
    fs::path path=fs::current_path()/("play-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Folder(){fs::create_directories(path);}
    ~Folder(){std::error_code ec;fs::remove_all(path,ec);}
};
void navigation() {
    Navigation graph;
    auto west=std::make_shared<District>(), east=std::make_shared<District>();
    west->node({-6,0,0},Area::Room);
    west->node({-3,0,0},Area::Street);
    west->link(0,1);
    east->node({3,0,0},Area::Street);
    east->node({6,0,0},Area::Entry);
    for (int i=2;i<300;++i) {
        east->node({3.*(i+1),0,0},Area::Room);
        east->link(i-1,i);
    }
    graph.rebuild({west,east});
    const auto route=graph.path({-6,0,0},{900,0,0},[](Id){return true;});
    require(route.steps.size()==302 && route.length==906, "Cross-district path and long search");
    graph.rebuild({east});
    require(graph.size()==300 && graph.path({3,0,0},{900,0,0},[](Id){return true;}).length==897,
            "Stale links after district removal");
    auto tied=std::make_shared<District>();
    tied->node({-1,0,0},Area::Room,12);
    tied->node({1,0,0},Area::Room);
    graph.rebuild({tied});
    const auto open=graph.path({0,0,0},{-1,0,0},[](Id){return true;});
    const auto closed=graph.path({0,0,0},{1,0,0},[](Id){return false;});
    require(open && open.steps.front().gate==12 && closed && !closed.steps.front().gate,
            "Nearest node tie across cells or gate filtering");
    auto d=std::make_shared<District>();
    auto a=d->node({0,0,0},Area::Entry), b=d->node({2,0,0},Area::Threshold,2), c=d->node({4,0,0},Area::Room);
    d->link(a,b); d->link(b,c);
    Feature door; door.id=2; door.kind=Kind::Door;
    door.center={2,1,0}; door.half={.1,1,.5};
    d->features.push_back(door);
    Town t;
    t.publish(d);
    glm::dvec3 p{0,0,0},q{4,0,0};
    require(t.select({0,1,0},{1,0,0},3)==2 && !t.select({0,1,0},{-1,0,0},3),"Ray");
    require(!t.route(p,q,false) && t.route(p,q).steps.size()==3,"Door policy");
    require(t.act(2,Action::Lock) && !t.act(2,Action::Open) && !t.route(p,q),"Locked door");
    require(t.act(2,Action::Unlock),"Unlock");
    const Obstacle wall{{3,0,0},.35f};
    require(!t.route(p,q,true,{&wall,1}),"Blocked link");
    Agent a1;
    a1.facing={1,0,0};
    Crowd crowd;
    Senses sight;
    sight.player=q;
    sight.visible=[](auto,auto){return false;};
    crowd.tick({&a1,1},t,sight,.1);
    require(a1.intent==Intent::Idle,"Saw through wall");
    sight.visible={};
    for (int i=0;i<36;++i) crowd.tick({&a1,1},t,sight,.1);
    require(a1.intent==Intent::Pursue && glm::distance(a1.feet,q)<.01 && t.find(2)->state.open,"Guard opening");
    require(t.act(2,Action::Break) && !t.act(2,Action::Close),"Broken door");
    std::vector<Agent> agents(16);
    for (auto& agent:agents) agent.go(q,Intent::Investigate);
    for(int i=0;i<4;++i) require(crowd.tick(agents,t,{},.1,4)==4,"Path budget");
    for (auto& agent:agents) require(agent.feet.x>0,"Starvation");
}
void prefab() {
    Folder dir;
    Prefab p;
    p.materials.emplace_back();
    p.parts.emplace_back();
    Part light;
    light.parent=0;
    light.intensity=4;
    p.parts.push_back(light);
    auto path=dir.path/"lamp.beprefab";
    writeFileReplacing(path,p.text());
    AssetOptions options; options.root=dir.path;
    AssetManager m(options);
    registerPrefabs(m);
    auto h=m.loadAsync<Prefab>("lamp.beprefab");
    m.wait();
    scene::Registry r;
    auto root=r.create(1);
    Instance inst;
    require(inst.refresh(r,m,root,h) && r.size()==3 && r.get<scene::Light>(inst.nodes()[1]),"Prefab instance");
    auto old=inst.nodes()[0];
    writeFileReplacing(path,"damaged"); m.poll(); m.wait();
    require(!inst.refresh(r,m,root,h) && r.alive(old),"Bad reload destroyed prefab");
    p.parts[0].name="New lamp";
    writeFileReplacing(path,p.text());m.poll();m.wait();
    require(inst.refresh(r,m,root,h) && !r.alive(old) && r.alive(root) && r.size()==3,"Refresh");
    inst.clear(r);
    require(r.size()==1,"Prefab leaked");
    p.parts[1].parent=1;
    try {p.validate();}catch(const std::invalid_argument&){return;}
    throw std::runtime_error("Circular prefab");
}
void animation() {
    using namespace motion;
    Skeleton s{{{"hip",-1,{}},{"knee",0,{0,-1,0}},{"foot",1,{0,-1,0}}}};
    Library lib(s,2);
    Frame frames[2]{};
    frames[1].root.x=1;
    lib.add("walk",frames,0,true);
    frames[0].pose.pelvis={0,1,0};
    lib.add("idle",frames);
    lib.pack();
    play::Animator player(lib);
    player.markers(0,{{.2f,"foot"}});
    player.play(0);
    auto v=player.advance(2.25f);
    require(std::abs(v.delta.x-2.5f)<1e-4 && v.events.size()==3,"Loop root or markers");
    player.play(1,.2f);
    auto p=player.advance(.1f).frame.pose;
    require(p.pelvis.y>.2f && p.pelvis.y<.8f,"Fade");
    Vec3 target={1,-.6f,0};
    reach(s,p,2,target,{0,0,1});
    Placement placeAt;
    motion::place(s,p,placeAt);
    require(length(placeAt.position[2]-target)<.005f,"Foot IK");
    scene::Registry r;
    scene::Entity bones[3];
    for (int i=0;i<3;++i) bones[i]=r.create(0,{},i?bones[i-1]:scene::Entity{});
    applyPose(r,bones,s,p);
    require(glm::distance(glm::vec3(r.worldMatrix(bones[2])[3]),glm::vec3(1,-.6f,0))<.005f,"Rig");
    Profiler perf;
    for (int i=0;i<300;++i) perf.record({double(i)});
    require(perf.size()==240 && perf.latest(239).milliseconds==60 && perf.percentile(.95)==287 &&
            perf.csv().starts_with("frame_ms"),"Profile");
    FrameSample first{};
    first.submission=1;
    first.generation=2;
    first.physics=7;
    perf.record(first);
    auto result=first;
    result.submission=2;
    perf.record(result);
    require(!perf.complete({}) && perf.csv().ends_with("7,,,\n"),"Pending queries are blank");
    result=first;
    result.generation=3;
    require(!perf.complete(result),"Swapchain generation mismatch");
    result.generation=2;
    result.physics=0;
    result.gpu=12;
    result.timed=result.counted=result.presented=true;
    require(perf.complete(result)&&!perf.complete(result)&&perf.latest(1).gpu==12&&
            perf.latest(1).physics==7&&!perf.latest().resolved,"Fence and simulation pairing");
    result.submission=2;
    result.timed=false;
    require(perf.complete(result)&&perf.csv().ends_with("7,,0,0\n")&&
            perf.detailedCsv().find("version,submission,generation")!=std::string::npos,"No timestamps");
    for(int i=0;i<240;++i)perf.record({});
    require(!perf.complete(result),"Expired sample");
}
constexpr glm::dvec3 home{-83*64.+32,0,-21*64.-32};
void settle(WorldRuntime& w) {
    using namespace std::chrono_literals;
    auto until=std::chrono::steady_clock::now()+45s;
    do {
        w.update(home,0);
        if (std::chrono::steady_clock::now()>until || w.stats().rejected) throw std::runtime_error("Stream: "+w.stats().lastError);
        std::this_thread::sleep_for(1ms);
    } while (!w.settled());
    require(w.ready(worldChunk(home)),"No simulation");
}
void house() {
    Folder dir;
    auto head=dir.path/"slot";
    WorldOptions o;
    o.seed=20261221;
    o.viewDistance=o.simulationDistance=16;
    o.interiorDistance=12;
    o.maxTiles=1;
    o.interactive=true;
    o.roomLighting=true;
    ledger::Table table;
    table.folder="town";
    table.origin=worldOrigin(o.seed);
    Id storage{},door{};
    Agent guard;
    {
        ledger::Ledger book(dir.path,table,{head});
        WorldRuntime w(o,nullptr,&book);
        settle(w);
        auto& t=w.town();
        auto d=t.districts().begin()->second;
        std::cout<<d->features.size()<<" features, "<<t.navigation().size()<<" nodes\n";
        for(auto& f:d->features) {
            if (f.kind!=Kind::Storage || f.floor<1) continue;
            for (auto& g:d->features) if (g.building==f.building && g.exterior && g.kind==Kind::Door) {
                for(auto link:d->nodes.at(g.node).links) {
                    auto& n=d->nodes.at(link);
                    if (n.area!=Area::Entry) continue;
                    auto path=t.route(n.position,f.center);
                    if (std::ranges::none_of(path.steps,[](auto& step){return step.area==Area::Stair;})) continue;
                    guard.feet=n.position;
                    storage=f.id; door=g.id;
                    break;
                }
                if (door) break;
            }
            if (storage) break;
        }
        require(storage && door,"No connected upstairs cupboard");
        // At this seed a side door meets a high retaining wall. It is a
        // real feature but cannot be an entrance to the street network.
        const auto* hillside=t.find(7369524244947873414ull);
        require(hillside && std::ranges::none_of(d->nodes.at(hillside->node).links,
            [&](auto i){return d->nodes.at(i).area==Area::Entry;}),"Retaining wall route");
        const auto threshold=d->nodes.at(t.find(door)->node).position;
        auto direction=threshold-guard.feet;
        direction.y=0;
        direction=glm::normalize(direction);
        const auto middle=threshold+glm::dvec3(0,1.15,0);
        auto obstructed=[&] {
            auto h=w.physics()->cast(w.local(middle-direction*.45),w.local(middle+direction*.45),.05f,physics::SeeLevel);
            return bool(h);
        };
        require(obstructed(),"Closed door has no collision");
        require(t.act(door,Action::Open) && !w.settled(),"Open house");
        w.update(home,0);
        require(w.ready(worldChunk(home)) && obstructed(),"Gap during asynchronous edit");
        settle(w);
        require(!obstructed(),"Open door still blocks passage");
        auto& motor=w.motor();
        motor.reset(w.local(guard.feet+glm::dvec3(0,.07,0)),float(std::atan2(direction.x,-direction.z)));
        character::Drive drive;
        drive.movement={0,1};
        drive.heading=float(std::atan2(direction.x,-direction.z));
        for(int step=0;step<80;++step) w.update(home,1./60,&drive);
        auto inside=w.absolute(motor.state().feet);
        std::cout<<"Door crossing "<<glm::dot(inside-threshold,direction)<<" m, elevation "<<inside.y-threshold.y<<" m\n";
        require(glm::dot(inside-threshold,direction)>.25 && inside.y>threshold.y-.4,"Motor crossing");
        require(t.find(door)->state.open && t.act(storage,Action::Open),"Rebake");
        inventory::Item hand;
        require(t.act(storage,Action::Take,&hand) && !t.act(storage,Action::Take,&hand) && hand.count==1,"Take");
        require(t.act(storage,Action::Store,&hand) && hand.empty() && t.act(storage,Action::Take,&hand),"Deposit");
        auto heard=t.events();
        Crowd ai;
        guard.hearing=3;
        const auto startY=guard.feet.y;
        ai.tick({&guard,1},t,{{},heard,{},{}},.1);
        require(guard.intent==Intent::Investigate,"Noise");
        for(int i=0;i<600 && guard.intent==Intent::Investigate;++i) ai.tick({&guard,1},t,{},.1);
        require(guard.intent==Intent::Search && guard.feet.y>startY+2,"Upstairs");
        w.update(home+glm::dvec3(8192,0,8192),0);
        require(!t.find(storage),"Eviction");
        settle(w);
        require(t.find(storage) && t.find(storage)->state.items==0,"Return");
        w.save(head,[&](const auto& tab){return guard.save()+"\n"+tab.text();});
        book.finish();
        auto high=home+glm::dvec3(0,600,0);
        w.spawn(22,high,{"box",{},glm::vec3(.2f),physics::Motion::Free,1});
        Grip grip;
        require(grip.grab(w,high+glm::dvec3(0,0,1),{0,0,-1}) && grip.pull(w,high+glm::dvec3(0,1,0)),"Grab");
        grip.drop();
        require(!grip.holding(),"Release");
    }
    auto file=readFile(head,1<<20);
    auto saved=ledger::Table::find(file);
    require(saved && Agent::load(file.substr(0,file.find('\n'))).feet==guard.feet,"Agent save");
    ledger::Ledger book(dir.path,*saved,{head});
    WorldRuntime w(o,nullptr,&book);
    settle(w);
    auto& t=w.town();
    require(t.find(door)->state.open && t.find(storage)->state.items==0 && t.find(storage)->state.open,"Reload furniture");
}
}
int main() try {
    navigation(); prefab(); animation(); house();
    std::cout<<"Gameplay passed\n";
} catch (const std::exception& e) { std::cerr<<e.what()<<'\n';return 1; }
