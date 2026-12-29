#include "Runtime/WorldWalls.hpp"
#include "Runtime/WorldRuntime.hpp"
#include "Runtime/WorldBuild.hpp"
#include "Modules/Physics/Ragdoll.hpp"
#include "Core/File.hpp"
#include <algorithm>
#include <atomic>
#include <set>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace be;
using namespace std::chrono_literals;
namespace fs = std::filesystem;
namespace {
void check(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }
constexpr glm::dvec3 home{32, 3, -32}, away{672, 3, -32};
struct Folder {
    fs::path path = fs::current_path() / ("world-check-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ~Folder() { std::error_code ec; fs::remove_all(path, ec); }
};
struct Display final : WorldDisplay {
    struct Page final : ResidentPage {
        Display& display;
        explicit Page(Display& d) : display(d) { ++display.live; }
        ~Page() override { --display.live; }
        void place(glm::vec3 p) override { ++display.published; display.last = p; }
    };
    size_t live{}, published{}, uploads{}, available = SIZE_MAX;
    glm::vec3 last{};
    float lastWall{};
    std::unique_ptr<ResidentPage> upload(const WorldPage& p) override {
        for (auto i : p.indices) check(i < p.vertices.size(), "Bad page index");
        for (auto i : p.lodIndices) check(i < p.vertices.size(), "Bad LOD index");
        for (const auto& d : p.parts) {
            check(d.firstIndex + d.indexCount <= p.indices.size() && d.indexCount % 3 == 0, "Bad range");
            for (const auto& l : d.lods) check(l.firstIndex + l.indexCount <= p.lodIndices.size(), "Bad LOD range");
        }
        if (p.vertices.size()==48*24) lastWall=p.parts.at(0).center.x;
        ++uploads;
        return std::make_unique<Page>(*this);
    }
    size_t availableBytes() const override { return available; }
};

WorldTile flat(WorldRequest r, std::stop_token) {
    const glm::vec3 points[]{{0,0,0},{64,0,0},{64,0,-64},{0,0,-64}};
    const uint32_t indices[]{0,1,2,0,2,3};
    WorldTile t;
    if (r.collision) {
        character::CollisionModel m{points, indices};
        character::Placement loc;
        t.collision = character::Collision::cook({&m,1}, {&loc,1});
    }
    for (size_t i : {0,3}) {
        WorldPage p;
        for (auto pt : points) p.vertices.push_back({pt, {0,1,0}, glm::vec4(1)});
        p.indices.assign(indices + i, indices + i + 3);
        p.parts.push_back({0,3});
        t.pages.push_back(std::move(p));
    }
    return t;
}
WorldOptions tiny() {
    WorldOptions o;
    o.seed = 20261221;
    o.viewDistance = 16;
    o.simulationDistance = 16;
    o.interiorDistance = 8;
    o.originDistance = 128;
    o.uploadBytes = flat({}, {}).pages[0].bytes();
    o.generate = flat;
    return o;
}
void settle(WorldRuntime& w, glm::dvec3 p, size_t budget = SIZE_MAX) {
    const auto until = std::chrono::steady_clock::now() + 60s;
    do {
        w.update(p, 0);
        check(w.stats().uploadedBytes <= budget, "Upload budget overrun");
        if (w.settled()) return;
        std::this_thread::sleep_for(1ms);
    } while (std::chrono::steady_clock::now() < until);
    throw std::runtime_error("Stream timed out: " + w.stats().lastError);
}
void plan() {
    WorldOptions o;
    o.viewDistance = 1400;
    const auto a = planWorld(o, {-1, 0, 1}, {240, 0, 0});
    check(a.front().tile == world::mesh::Tile{0,-1,-1} && a.front().interiors, "Focus at negative coordinates");
    check(worldChunk({-64,0,64}) == world::ChunkPos{-1,-1}, "Chunk boundary");
    check(a == planWorld(o, {-1, 0, 1}, {240, 0, 0}), "Unstable priority");
    check(a != planWorld(o, {-1, 0, 1}, {-240, 0, 0}), "No lookahead");
    auto wide = o;
    wide.viewDistance = 16384;
    wide.maxTiles = 65536;
    const auto all = planWorld(wide, {-64, 0, 128}, {-300, 0, 300});
    check(all.size() >= 512, "Wide plan too small");
    for (unsigned budget : {1u, 13u, 128u, 257u, 512u}) {
        wide.maxTiles = budget;
        const auto prefix = planWorld(wide, {-64, 0, 128}, {-300, 0, 300});
        check(prefix.size() == budget && std::equal(prefix.begin(), prefix.end(), all.begin(), all.begin() + budget),
              "Tile budget changed priority or tie order");
    }
    std::set<std::pair<int,int>> used;
    bool shell = false, distant = false;
    for (const auto& r : a) {
        shell |= !r.interiors && r.tile.level == 0;
        distant |= r.tile.level > 0;
        const auto c = r.tile.origin();
        for (int x = 0; x < world::mesh::Span[r.tile.level]; ++x)
            for (int z = 0; z < world::mesh::Span[r.tile.level]; ++z)
                check(used.emplace(c.x+x,c.z+z).second,"Overlapping LOD coverage");
    }
    check(shell && distant, "Missing detail tiers");
}

void jobs() {
    Display display;
    auto o = tiny();
    std::atomic<bool> began{}, cancelled{};
    o.generate = [&](WorldRequest r, std::stop_token stop) {
        if (r.tile.x == 0) {
            began = true;
            while (!stop.stop_requested()) std::this_thread::sleep_for(1ms);
            cancelled = true;
        }
        return flat(r, stop);
    };
    {
        WorldRuntime w(o, &display);
        w.update(home, 0);
        for (int i = 0; i < 1000 && !began; ++i) std::this_thread::sleep_for(1ms);
        check(began, "Worker not started");
        settle(w, away, o.uploadBytes);
        check(cancelled && w.stats().cancelled == 1 && display.uploads == 2 && display.live == 2, "Stale worker published");
        check(w.ready({10,0}) && w.stats().tiles == 1 && w.stats().originShifts == 1, "Wrong tile");
        check(w.absolute(w.local(away)) == away && display.last == glm::vec3(0), "Wrong page placement");
        display.available = 0;
        settle(w, {800,3,-32});
        check(!w.ready({12,0}) && w.stats().rejected == 1 && display.live == 0, "Device budget");
        display.available = SIZE_MAX;
        w.retry();
        settle(w, {800,3,-32});
        check(w.ready({12,0}) && display.live == 2, "Retry");
    }
    check(!display.live, "Leaked page");
    o = tiny();
    o.gpuBytes = o.uploadBytes;
    WorldRuntime limited(o, &display);
    settle(limited, home);
    check(limited.stats().rejected == 1 && !display.live, "Over-budget tile published");

    o.gpuBytes = 2 * o.uploadBytes;
    WorldRuntime tight(o, &display);
    settle(tight, {62,3,-32}, o.uploadBytes);
    check(tight.ready({0,0}) && !tight.ready({1,0}) && tight.stats().rejected == 1, "Budget priority");
    settle(tight, {66,3,-32}, o.uploadBytes);
    check(!tight.ready({0,0}) && tight.ready({1,0}) && tight.stats().gpuBytes == o.gpuBytes, "Focus did not evict neighbour");
    settle(tight, {62,3,-32}, o.uploadBytes);
    check(tight.ready({0,0}) && !tight.ready({1,0}) && display.live == 2, "Evicted tile stayed rejected");
}

void residency() {
    auto o = tiny();
    Display display;
    {
        WorldRuntime w(o, &display);
        const auto deadline = std::chrono::steady_clock::now() + 5s;
        while (!display.live && std::chrono::steady_clock::now() < deadline) {
            w.update(home, 0);
            std::this_thread::sleep_for(1ms);
        }
        check(display.live == 1 && !display.published && !w.ready({0,0}), "Half a tile became visible");
        settle(w, away, o.uploadBytes);
        check(display.live == 2 && display.published == 2 && w.stats().cancelled == 1, "Staged page leaked");
    }
    o.viewDistance = 84;
    o.simulationDistance = 80;
    o.interiorDistance = 32;
    o.originDistance = 64;
    WorldRuntime w(o, &display);
    settle(w, home, o.uploadBytes);
    check(w.ready({0,0}) && w.ready({1,0}), "Missing neighbour collision");
    auto id = w.spawn(41, {62,1,-32}, {"lamp", "on", glm::vec3(.2f), physics::Motion::Fixed});
    auto body = w.scene().get<scene::RigidBody>(id)->id();
    auto child = w.scene().create(0, {{0,1,0}}, id);
    w.scene().set(id, {{66,1,-32}});
    w.update(home, 0);
    check(w.scene().chunk(child) == world::ChunkPos{1,0}, "Live attachment migration");
    settle(w, {72,3,-32}, o.uploadBytes);
    check(w.scene().alive(id) && w.scene().alive(child) && w.physics()->contains(body), "Rebase recycled a live entity");
    check(w.absolute(w.physics()->get(body).position) == glm::dvec3(66,1,-32) &&
          w.absolute(glm::vec3(w.scene().worldMatrix(child)[3])) == glm::dvec3(66,2,-32), "Origin shifted twice");
    w.physics()->setMotion(body, physics::Motion::Free);
    settle(w, away);
    check(!w.scene().alive(id) && !w.physics()->contains(body), "Memory eviction");
    settle(w, {72,3,-32});
    auto back = w.scene().find(41);
    check(back && w.scene().get<WorldObject>(back)->data == "on", "RAM backing store");
    const auto reloaded = w.physics()->get(w.scene().get<scene::RigidBody>(back)->id());
    check(reloaded.motion == physics::Motion::Free, "Motion change lost");
    check(reloaded.collision == physics::CollisionMode::Automatic, "Wrong default for a version 1 object");
}

// A fast, bulky body has to keep its collision policy through an origin
// shift and streaming before it can hit and wake a sleeping figure.
void streamedImpact() {
    using physics::CollisionMode;
    auto options = tiny();
    std::shared_ptr<physics::World> world;
    options.instantiate = [&](scene::Registry& registry, scene::Entity e, const WorldObject& object) {
        physics::Body ball;
        ball.shape = physics::Shape::sphere(.2f);
        ball.mass = object.mass;
        scene::bindBody(registry, e, world, ball);
    };
    WorldRuntime w(options);
    world = w.physics();
    settle(w, home);
    const auto initial = w.spawn(7, home, {"ballast", {}, {}, physics::Motion::Free, .5f, CollisionMode::Continuous});
    auto id = w.scene().get<scene::RigidBody>(initial)->id();
    check(world->get(id).collision == CollisionMode::Continuous, "Spawn ignored collision policy");
    world->setVelocity(id, {120, 0, 0});
    settle(w, away);
    check(!world->contains(id), "Test body stayed resident");
    settle(w, home);
    const auto back = w.scene().find(7);
    check(back && w.scene().get<scene::RigidBody>(back), "Missing reloaded projectile");
    id = w.scene().get<scene::RigidBody>(back)->id();
    check(world->get(id).collision == CollisionMode::Continuous, "Streaming lost collision policy");

    physics::Limb limb;
    limb.shape = physics::Shape::box({.04f, .25f, .18f});
    limb.mass = 8;
    auto anatomy = std::make_shared<physics::Anatomy>(std::vector{limb});
    const physics::Pose target[]{{w.local(home + glm::dvec3(1, 0, 0))}};
    physics::Ragdoll figure(*world, anatomy, target);
    figure.release(0);
    check(figure.resting(), "Target is not asleep");
    w.update(home, 1. / 60);
    bool struck = false;
    for (const auto& c : world->contacts()) {
        if ((c.a == id && figure.limb(c.b) == 0) || (c.b == id && figure.limb(c.a) == 0))
            struck = c.impulse > 0;
    }
    check(struck && !figure.resting(), "Fast body missed the sleeping limb");
    w.erase(back);
    w.update(home, 1. / 60);
    check(figure.recover(target), "A woken figure could not recover");
    for (int tick = 0; tick < 90; ++tick) {
        figure.follow(target);
        w.update(home, 1. / 60);
    }
    check(!figure.recovering() && figure.idle() && !figure.released(), "Recovery did not finish");
    check(glm::distance(figure.centre(), target[0].position) < .01f, "Recovery missed the target");
}

void walkAcrossBoundary() {
    auto o = tiny();
    o.viewDistance = 75;
    o.simulationDistance = 72;
    o.originDistance = 64;
    WorldRuntime w(o);
    glm::dvec3 player{62,.05,-32};
    settle(w, player);
    w.motor().reset(w.local(player), 0);
    character::Drive right;
    right.movement = {1,0};
    right.face = true;
    for (int i = 0; i < 150; ++i) {
        w.update(player, 1. / 60, &right);
        const auto next = w.absolute(w.motor().state().feet);
        check(glm::distance(player, next) < .3 && next.y > -.1, "Character jumped during rebase");
        player = next;
    }
    check(player.x > 65 && w.stats().originShifts == 1 && w.motor().state().grounded, "Walk across streamed floors");
}

void saveAndTravel() {
    Folder dir;
    fs::create_directories(dir.path);
    const auto head = dir.path / "slot";
    auto o = tiny();
    o.instantiate = [](scene::Registry& scene, scene::Entity e, const WorldObject& object) {
        if (object.prefab == "crate") scene.emplace<scene::Light>(scene.create(0, {{0,1,0}}, e));
    };
    const std::string payload("changed\0contents",16);
    constexpr uint64_t crate = 0xf13456789abcde00ull;
    auto save = [&](WorldRuntime& w, ledger::Ledger& book) {
        const auto id = w.save(head, [](const ledger::Table& t) { return "PLAYER\n" + t.text(); });
        book.finish();
        const auto notices = book.notices();
        check(notices.size() == 1 && notices.front().request == id && notices.front().kind == ledger::Notice::Kind::Saved, "Save failed");
    };
    {
        ledger::Table t;
        t.origin = worldOrigin(o.seed);
        t.folder = "world";
        ledger::Ledger book(dir.path, t, {head});
        WorldRuntime w(o, nullptr, &book);
        settle(w, home);
        check(w.ready({0,0}), "Home not loaded");
        const auto e = w.spawn(crate, home, {"crate", "before", glm::vec3(.25f)});
        const auto body = w.scene().get<scene::RigidBody>(e)->id();
        w.physics()->setVelocity(body, {1,0,0});
        w.physics()->setCollision(body, physics::CollisionMode::Discrete);
        for (int i = 0; i < 10; ++i) w.update(home, 1./60);
        check(w.scene().local(e).position.y < home.y, "Simulation not running");
        w.scene().get<WorldObject>(e)->data = payload;
        const auto exact = w.physics()->get(body);
        settle(w, away);
        check(!w.scene().alive(e) && !w.physics()->contains(body) && w.scene().size()==0, "Unload left entity or collider");
        settle(w, home);
        const auto restored = w.scene().find(crate);
        check(restored && restored != e && w.scene().size() == 2, "Identity or attachment lost");
        auto now = w.scene().get<scene::RigidBody>(restored)->id();
        const auto data = w.physics()->get(now);
        check(glm::distance(data.position, exact.position) < 1e-4f && data.velocity == exact.velocity, "Physics snapshot");
        check(data.collision == physics::CollisionMode::Discrete, "Runtime collision change lost");
        check(w.scene().get<WorldObject>(restored)->data == payload, "Data lost");
        save(w, book);
        w.physics()->place(now, {{97,2,-32}, {1,0,0,0}});
        w.update(home,0);
        check(!w.scene().find(crate), "Crossing to unloaded chunk");
        settle(w, {96,3,-32});
        check(w.scene().find(crate) && w.scene().size()==2, "Migration failed");
        save(w, book);
    }
    {
        const auto table = ledger::Table::find(readFile(head, 1<<20));
        check(table.has_value(), "Save head");
        ledger::Ledger book(dir.path, *table, {head});
        WorldRuntime w(o, nullptr, &book);
        settle(w, home);
        check(!w.scene().find(crate), "Ghost record after migration");
        settle(w, {96,3,-32});
        auto e = w.scene().find(crate);
        check(e && w.scene().get<WorldObject>(e)->data == payload, "Reopened save lost entity");
        const auto saved = w.scene().get<scene::RigidBody>(e)->id();
        check(w.physics()->get(saved).collision == physics::CollisionMode::Discrete, "Save lost collision policy");
        w.erase(e);
        settle(w, home);
        settle(w, {96,3,-32});
        check(!w.scene().find(crate), "Erased item returned");
        auto other = o;
        ++other.seed;
        bool failed = false;
        try { WorldRuntime wrong(other, nullptr, &book); } catch (const std::invalid_argument&) { failed = true; }
        check(failed, "Wrong seed accepted");
    }
}

void wallBudget() {
    auto options = tiny();
    options.uploadBytes = 48*(24*sizeof(Vertex)+36*sizeof(uint32_t))+sizeof(DrawRange);
    options.generate = [](WorldRequest r,std::stop_token token) {
        auto t = flat(r,token);
        if (r.collision) for (int i=0;i<2;++i) {
            physics::WallSpec wall;
            wall.key = {71,0,i};
            wall.base.position = {27.f+float(i)*10,0,-32};
            t.walls.push_back(wall);
        }
        return t;
    };
    Display display;
    WorldRuntime w(options,&display);
    settle(w,home,options.uploadBytes);
    check(w.ready({0,0}) && w.walls().size()==2 && display.live==4 && display.published==4,
          "Partial wall page publication");
    for (auto key : w.walls()) {
        auto* wall = w.wall(key);
        wall->hit(1,wall->centre(20),{0,0,160});
    }
    w.update(home,1./60); // Release.
    w.update(home,1./60); // First integration, drawn at the previous pose.
    w.update(home,1./60);
    check(w.stats().uploadedBytes==options.uploadBytes,"Expected one moving wall upload");
    // With a budget of one wall, the second must eventually catch up even
    // while the first is still moving.
    const auto prev = display.lastWall;
    w.update(home,1./60);
    check(w.stats().uploadedBytes==options.uploadBytes && prev!=display.lastWall && display.live==4,
          "A moving wall starved another page");
    display.available = 1024;
    WorldRuntime tight(options,&display);
    settle(tight,home,options.uploadBytes);
    check(tight.stats().rejected && !tight.ready({0,0}) && tight.walls().empty() && display.live==4,
          "Failed wall staging leaked render or collision state");
    display.available = SIZE_MAX;
    tight.retry();
    settle(tight,home,options.uploadBytes);
    check(tight.ready({0,0}) && tight.walls().size()==2,"Wall staging retry failed");
}

// The detail request changes while collision stays live. Trigger a hit
// between wall uploads, after staging has read the original tile.
void wallSwap() {
    auto o = tiny();
    o.uploadBytes = 48*(24*sizeof(Vertex)+36*sizeof(uint32_t))+sizeof(DrawRange);
    constexpr physics::WallKey key{81,0,1};
    o.generate = [](WorldRequest req, std::stop_token stop) {
        auto t = flat(req,stop);
        if (req.collision && req.tile.origin()==world::ChunkPos{0,0}) {
            for (int i=0; i<3; ++i) {
                if (req.interiors && i!=1) continue;
                physics::WallSpec s;
                s.key={81,0,i};
                s.base.position={22.f+10*i,0,-32};
                t.walls.push_back(s);
            }
        }
        return t;
    };
    Display display;
    WorldRuntime w(o,&display);
    settle(w,home,o.uploadBytes);
    auto* wall=w.wall(key);
    check(wall && w.walls().size()==1,"Original partition missing");
    const glm::dvec3 next{75,3,-32};
    const auto until=std::chrono::steady_clock::now()+10s;
    do {
        w.update(next,0);
        if (display.lastWall==22.f) break;
        std::this_thread::sleep_for(1ms);
    } while (std::chrono::steady_clock::now()<until && !w.settled());
    check(display.lastWall==22.f && w.wall(key)==wall,"No intermediate wall upload");
    check(wall->hit(1,wall->centre(20),{0,0,180}),"Missed pending impact");
    w.update(next,1./60);
    settle(w,next,o.uploadBytes);
    wall=w.wall(key);
    check(wall && wall->supported()==47 && wall->save().serial==1,"Publishing a new tile rewound a live impact");
    const auto body=wall->pieces(false)[20].body;
    settle(w,home,o.uploadBytes);
    check(w.walls().size()==1 && w.wall(key)->pieces(false)[20].body==body,"Retained fragment lost its solver body");
    for (int i=0; i<420; ++i) w.update(home,1./60);
    check(!w.physics()->awake(body),"Fragment did not sleep on the floor");
    const auto uploads=display.uploads;
    for (int i=0; i<8; ++i) w.update(home,1./60);
    check(display.uploads==uploads,"Sleeping fragment triggered redundant uploads");
    w.physics()->push(body,{0,60,0});
    for (int i=0; i<3; ++i) w.update(home,1./60);
    check(display.uploads>uploads,"Wake-up did not refresh the page");
}
void wallStateVersions() {
    const physics::WallSpec spec;
    const auto legacy = world::decodeWall(spec,"1 8 6 8 4 3 0.15 0 1 6 210 0 0");
    check(legacy.serial==8 && legacy.strengths.at(0).second==210 && legacy.damage.empty() &&
          legacy.members.empty() && legacy.pending.empty(),"Changed legacy wall defaults");
    auto current = legacy;
    current.damage.emplace_back(5,.3456789f);
    const auto bytes = world::encodeWall(spec,current);
    check(world::decodeWall(spec,bytes).damage==current.damage,"Damage precision lost");
    for (const auto& bad : {bytes.substr(0,bytes.size()-1),bytes+" 1",std::string("3 8 6 0 4 3 .15 0 0 0 0")}) {
        bool rejected = false;
        try { (void)world::decodeWall(spec,bad); } catch (const std::runtime_error&) { rejected = true; }
        check(rejected,"Bad wall record accepted");
    }
}

void damagedTravel() {
    auto o=tiny();
    o.uploadBytes=1u<<20;
    constexpr physics::WallKey key{188,1,2};
    o.generate=[key](WorldRequest r,std::stop_token stop) {
        auto t=flat(r,stop);
        if (r.collision && r.tile.origin()==world::ChunkPos{0,0}) {
            physics::WallSpec s;
            s.key=key;
            s.base.position={32,1.5f,-32};
            s.base.rotation=glm::angleAxis(.4f,glm::vec3(0,1,0));
            s.preset(physics::WallMaterial::Brick);
            s.members={{971,physics::MemberKind::Beam,{0,1,2},{3.8f,.22f,.44f},80,{0,7},{}}};
            t.walls.push_back(s);
        }
        return t;
    };
    Display display;
    WorldRuntime w(o,&display);
    settle(w,home);
    const auto strike=[&](unsigned serial,uint16_t cell,float strength){
        auto* wall=w.wall(key);
        check(wall && wall->hit(serial,wall->centre(cell),wall->spec().base.rotation*glm::vec3(0,0,-strength)),
              "Missed travelling wall");
        w.update(home,1./60);
    };
    const auto travel=[&]{
        const auto a=w.wall(key)->save();
        settle(w,away);
        check(!w.wall(key) && w.stats().originShifts,"Failed to unload damaged partition");
        settle(w,home);
        const auto b=w.wall(key)->save();
        check(a.serial==b.serial && a.damage==b.damage && a.broken==b.broken && a.pending==b.pending &&
              a.debris.size()==b.debris.size() && b.members.size()==1,"Damage or queue changed on reload");
        const auto same=[](const auto& x,const auto& y){
            return glm::distance(x.pose.position,y.pose.position)<.0001f &&
                   std::abs(glm::dot(x.pose.rotation,y.pose.rotation))>.99999f &&
                   glm::distance(x.velocity,y.velocity)<.0001f && glm::distance(x.spin,y.spin)<.0001f && x.asleep==y.asleep;
        };
        check(same(a.members[0],b.members[0]) && a.members[0].released==b.members[0].released,"Beam state lost");
        for (size_t i=0;i<b.debris.size();++i)
            check(a.debris[i].cells==b.debris[i].cells && same(a.debris[i],b.debris[i]),"Moving group lost");
        check(w.physics()->stats().bodies==1+b.debris.size()+(w.wall(key)->supported()?1:0),"Extra bodies on reload");
    };
    const auto before=display.uploads;
    strike(1,20,80);strike(2,20,80);
    check(display.uploads>before && w.wall(key)->save().damage.size()==4,"Fatigue did not update wall page");
    travel();
    strike(3,20,80);strike(4,0,55);strike(5,7,55);
    auto* wall=w.wall(key);
    check(!wall->supported() && wall->groups()==2 && wall->save().members[0].released,"Supports did not release");
    // Cut the two bonds adjoining cell 0 in the descending slab.
    check(wall->separate(0,std::array<uint16_t,2>{0,1}),"Could not schedule travelling split");
    travel();
    w.update(home,1./60);
    check(w.wall(key)->groups()==3 && !w.wall(key)->pending(),"Pending split lost");
    travel();
    for(int i=0;i<360;++i)w.update(home,1./60);
    check(w.wall(key)->save().members[0].asleep,"No beam sleep");
    travel();
}

void wallTravel() {
    Folder dir;
    auto o = tiny();
    o.uploadBytes = 1u<<20;
    constexpr physics::WallKey key{0xff12345678123456ULL,3,51};
    o.generate = [key](WorldRequest r,std::stop_token token) {
        auto t = flat(r,token);
        if (r.collision && r.tile.origin()==world::ChunkPos{0,0}) {
            physics::WallSpec wall;
            wall.key=key;
            wall.base.position={32,0,-32};
            wall.base.rotation=glm::angleAxis(.7f,glm::vec3(0,1,0));
            t.walls.push_back(wall);
        }
        return t;
    };
    const auto head=dir.path/"saved";
    const auto verify=[&](WorldRuntime& w) {
        auto* wall=w.wall(key);
        check(wall && wall->groups()==1 && wall->supported()==47,"Missing wall state");
        check(wall->bonds()[0].strength==312.f,"Strength override lost");
        check(w.physics()->stats().bodies==2,"Duplicate debris after reload");
        const auto across=wall->spec().base.rotation*glm::vec3(0,0,.3f);
        auto blocked=[&](int i) {
            const auto c=wall->centre(uint16_t(i));
            return bool(w.physics()->cast(c-across,c+across));
        };
        check(!blocked(20) && blocked(21),"Hole did not survive streaming");
        return w.physics()->get(wall->pieces(false)[20].body);
    };
    physics::Body expected;
    {
        ledger::Table t;
        t.origin=worldOrigin(o.seed);
        t.folder="world";
        ledger::Ledger book(dir.path,t,{head});
        Display display;
        WorldRuntime w(o,&display,&book);
        settle(w,home);
        check(w.walls()==std::vector<physics::WallKey>{key},"Missing partition");
        auto* wall=w.wall(key);
        wall->strength(0,312);
        const auto before=display.uploads;
        wall->hit(77,wall->centre(20),wall->spec().base.rotation*glm::vec3(0,0,170));
        for(int i=0;i<12;++i)w.update(home,1./60);
        expected=verify(w);
        check(display.uploads>before && display.live==3,"Wall was not redrawn in place");
        const auto old=wall->pieces()[20].body;
        settle(w,away);
        check(!w.wall(key)&&!w.physics()->contains(old)&&w.stats().originShifts,"Wall leaked across unload");
        settle(w,home);
        const auto now=verify(w);
        check(glm::distance(now.position,expected.position)<.0001f&&glm::distance(now.velocity,expected.velocity)<.0001f,
              "Fragment pose or velocity lost on return");
        check(!w.wall(key)->hit(77,w.wall(key)->centre(21),{0,0,300}),"Duplicate accepted after travel");
        w.save(head,[](const ledger::Table& table){return table.text();});
        book.finish();
        check(fs::exists(head),"Wall save failed");
    }
    {
        const auto table=ledger::Table::find(readFile(head,1<<20));
        check(bool(table),"No wall save table");
        ledger::Ledger book(dir.path,*table,{head});
        WorldRuntime w(o,nullptr,&book);
        settle(w,away);
        settle(w,home);
        const auto now=verify(w);
        check(glm::distance(now.position,expected.position)<.0001f&&glm::distance(now.velocity,expected.velocity)<.0001f,
              "Fragment save differs from the live state");
    }
    // No ledger: keep the same state in memory.
    WorldRuntime ram(o);
    settle(ram,home);
    auto* wall=ram.wall(key);
    wall->strength(0,312);
    wall->hit(2,wall->centre(20),wall->spec().base.rotation*glm::vec3(0,0,170));
    for(int i=0;i<12;++i)ram.update(home,1./60);
    settle(ram,away);
    settle(ram,home);
    verify(ram);
}

void realTown() {
    auto o = tiny();
    o.generate = {};
    o.partitionsPerTile = 2;
    o.uploadBytes = 1u << 20;
    o.commitMilliseconds = 10;
    world::Generator g(o.seed);
    for (int r = 0; r < 20; ++r)
        for (int z = -r; z <= r; ++z)
            for (int x = -r; x <= r; ++x) {
                if (std::max(std::abs(x), std::abs(z)) != r) continue;
                for (const auto& place : g.settlements(x,z)) {
                    if (place.kind != world::SettlementKind::Town) continue;
                    const auto c = world::WorldPos::at(place.gx, place.gz).chunk;
                    if (g.plots(c).empty()) continue;
                    Display view;
                    WorldRuntime w(o, &view);
                    const glm::dvec3 point{c.x*64.+32, 0, -c.z*64.-32};
                    settle(w, point, o.uploadBytes);
                    if (!w.ready(c)) throw std::runtime_error("Town was not loaded: " + w.stats().lastError);
                    check(w.stats().interiors && view.live && view.live == view.published, "Empty town");
                    check(!w.walls().empty(),"No generated partition");
                    auto* wall=w.wall(w.walls().front());
                    const auto center=wall->centre(20);
                    const auto normal=wall->spec().base.rotation*glm::vec3(0,0,1);
                    check(wall->hit(1,center,normal*200.f),"Missed generated wall");
                    for (int i=0;i<10;++i) w.update(point,1./60);
                    check(!w.physics()->cast(center-normal*.11f,center+normal*.11f,0,physics::SeeLevel),
                          "Original static wall still blocks a hole");
                    const auto p = w.local(point);
                    const auto hit = w.physics()->cast(p + glm::vec3(0,2000,0), p - glm::vec3(0,2000,0), 0, physics::SeeLevel);
                    check(bool(hit), "No ground collision");
                    std::cout << "Town (" << c.x << ", " << c.z << "): " << w.stats().interiors << " interiors, "
                              << view.live << " pages, " << w.stats().gpuBytes << " bytes\n";
                    return;
                }
            }
    throw std::runtime_error("No settlement for integration test");
}
} // namespace
int main() try {
    plan();
    jobs();
    residency();
    streamedImpact();
    walkAcrossBoundary();
    saveAndTravel();
    wallBudget();
    wallSwap();
    wallTravel();
    wallStateVersions();
    damagedTravel();
    realTown();
    std::cout << "World planning, streaming, collision, migration and saves passed\n";
    return 0;
} catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
