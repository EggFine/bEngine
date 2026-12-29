#include "Runtime/WorldRuntime.hpp"
#include "Runtime/WorldBuild.hpp"
#include "Runtime/WorldObjects.hpp"
#include "Runtime/WorldWalls.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <optional>
#include <thread>

namespace be {
namespace {
using Tile = world::mesh::Tile;
using Clock = std::chrono::steady_clock;
struct Order {
    bool operator()(Tile a, Tile b) const { return std::tie(a.level, a.x, a.z) < std::tie(b.level, b.x, b.z); }
};
glm::dvec3 corner(world::ChunkPos c) {
    return {double(c.x) * world::ChunkMetres, 0, -double(c.z) * world::ChunkMetres};
}

struct Resident {
    WorldRequest request;
    uint32_t region{};
    std::vector<std::unique_ptr<ResidentPage>> pages;
    std::vector<world::ResidentWall> walls;
    size_t bytes{}, buildings{}, interiors{};
    void place(glm::dvec3 origin) {
        const auto offset = glm::vec3(corner(request.tile.origin()) - origin);
        for (auto& page : pages) page->place(offset);
        for (auto& w : walls) if (w.page) w.page->place(offset);
    }
};
struct Product {
    Clock::time_point dispatched{};
    WorldRequest request;
    WorldTile tile;
    std::string error;
    size_t next{};
    Resident staged;
    struct Partition {
        physics::WallState state;
        std::optional<size_t> live;
        bool retain{};
    };
    std::vector<Partition> partitions;
};

// At most one running generation and one partially uploaded tile. The owner
// selects the next request from the latest plan, never a stale FIFO.
class Worker {
    std::mutex lock_;
    std::condition_variable_any wake_;
    Clock::time_point dispatched_{};
    std::optional<WorldRequest> job_;
    play::Changes changes_;
    std::optional<Product> result_;
    std::stop_source cancel_;
    std::jthread thread_;
public:
    explicit Worker(const WorldOptions& options) : thread_([this, &options](std::stop_token exit) {
        world::TileBuilder builder(options);
        std::unique_lock guard(lock_);
        while (wake_.wait(guard, exit, [&] { return job_.has_value(); })) {
            Product done;
            done.request = *job_;
            done.dispatched = dispatched_;
            job_.reset();
            auto changes = std::move(changes_);
            const auto stop = cancel_.get_token();
            guard.unlock();
            try {
                if (!stop.stop_requested()) {
                    if (options.generate) done.tile = options.generate(done.request, stop);
                    else done.tile = builder.build(done.request, stop, changes);
                }
            } catch (const std::exception& e) {
                done.error = e.what();
            } catch (...) {
                done.error = "Tile generation failed";
            }
            guard.lock();
            result_.emplace(std::move(done));
        }
    }) {}
    ~Worker() {
        cancel_.request_stop();
        thread_.request_stop();
        wake_.notify_one();
    }
    // start, cancel and take are only called by the owning thread.
    void start(WorldRequest req, play::Changes changes) {
        std::lock_guard guard(lock_);
        cancel_ = std::stop_source{};
        dispatched_ = Clock::now();
        job_ = req;
        changes_ = std::move(changes);
        wake_.notify_one();
    }
    bool cancel() { return cancel_.request_stop(); }
    bool take(std::optional<Product>& dest) {
        std::lock_guard guard(lock_);
        if (!result_) return false;
        if (!cancel_.stop_requested()) dest = std::move(result_);
        result_.reset();
        return true;
    }
};
} // namespace

struct WorldRuntime::Impl {
    WorldOptions options;
    WorldDisplay* display;
    ledger::Ledger* ledger;
    std::shared_ptr<physics::World> physical = std::make_shared<physics::World>();
    character::Motor motor{physical};
    world::Objects objects;
    world::WallStore wallStore;
    play::Town town;
    world::Chunks rebuilding;
    WorldStats stats;
    std::map<Tile, Resident, Order> resident;
    struct Rejection { WorldRequest request; std::optional<size_t> required; };
    std::map<Tile, Rejection, Order> rejected;
    world::Chunks active;
    glm::dvec3 origin{}, previous{}, speed{};
    bool started = false;
    uint32_t region = 1;
    int64_t tick{};
    size_t wallCursor{};
    std::vector<std::pair<world::ResidentWall*,glm::vec3>> moving;
    std::vector<WorldRequest> plan;
    std::map<Tile, size_t, Order> rank;
    std::optional<WorldRequest> running;
    std::optional<Product> pending;
    Worker worker; // Destroy/join first, while all the options are still alive.

    Impl(WorldOptions o, WorldDisplay* display_, ledger::Ledger* ledger_)
        : options(std::move(o)), display(display_), ledger(ledger_), objects(physical, options, ledger), wallStore(ledger), town(ledger), worker(options) {
        if (ledger && ledger->origin() != worldOrigin(options.seed)) throw std::invalid_argument("Incompatible world save");
        if (!options.commitsPerFrame || !options.uploadBytes || !options.gpuBytes ||
            !(options.originDistance >= world::ChunkMetres && std::isfinite(options.originDistance)) ||
            !(options.commitMilliseconds > 0 && std::isfinite(options.commitMilliseconds)))
            throw std::invalid_argument("Invalid runtime budget");
        (void)planWorld(options, {});
    }

    bool wanted(const WorldRequest& r) const {
        auto it = rank.find(r.tile);
        return it != rank.end() && plan[it->second] == r;
    }
    bool missing(const WorldRequest& r) const {
        const auto it = resident.find(r.tile);
        return (it == resident.end() || it->second.request != r ||
                (r.interiors && rebuilding.contains(r.tile.origin()))) && !rejected.contains(r.tile);
    }
    void remove(Tile key) {
        auto it = resident.find(key);
        auto& old = it->second;
        if (old.region) {
            for (auto& wall : old.walls) if (wall.wall) wallStore.store(key.origin(), wall, tick);
            town.retire(key.origin());
            rebuilding.erase(key.origin());
            active.erase(key.origin());
            motor.unload(old.region);
        }
        stats.gpuBytes -= old.bytes;
        stats.buildings -= old.buildings;
        stats.interiors -= old.interiors;
        resident.erase(it);
    }
    // Count the higher-priority residents that cannot be evicted. Reconsider
    // budget failures only when the new order or a smaller replacement fits.
    void reconsider() {
        if (rejected.empty()) return;
        size_t available = options.gpuBytes;
        for (const auto& r : plan) {
            auto failed = rejected.find(r.tile);
            if (failed != rejected.end() && failed->second.required && *failed->second.required <= available)
                rejected.erase(failed);
            if (auto it = resident.find(r.tile); it != resident.end()) available -= it->second.bytes;
        }
    }
    void replan(glm::dvec3 p, glm::dvec3 velocity) {
        auto next = planWorld(options, p, velocity);
        if (next == plan) return;
        plan = std::move(next);
        rank.clear();
        for (size_t i = 0; i < plan.size(); ++i) rank.emplace(plan[i].tile, i);
        stats.desired = plan.size();
        std::erase_if(rejected, [&](const auto& pair) { return !wanted(pair.second.request); });
        const auto obsolete = [&](const WorldRequest& req) {
            // A teleport or a fast turn must not hold up the floor below us.
            return !wanted(req) || (!plan.empty() && req != plan.front() && missing(plan.front()) &&
                                    !active.contains(plan.front().tile.origin()) &&
                                    (!pending || pending->request != plan.front()));
        };
        if (running && obsolete(*running) && worker.cancel()) ++stats.cancelled;
        if (pending && obsolete(pending->request)) {
            pending.reset();
            ++stats.cancelled;
        }
        // Capture exact body state before retiring any supporting floor.
        auto keep = active;
        std::vector<Tile> retire;
        for (const auto& [key, tile] : resident) {
            if (rank.contains(key)) continue;
            retire.push_back(key);
            if (tile.region) keep.erase(key.origin());
        }
        if (!retire.empty()) {
            objects.sync(keep, origin, tick);
            for (auto key : retire) remove(key);
        }
        reconsider();
    }
    void rebase(glm::dvec3 p, world::ChunkPos focus) {
        if (std::max(std::abs(p.x - origin.x), std::abs(p.z - origin.z)) < options.originDistance) return;
        const auto next = corner(focus);
        const auto delta = glm::vec3(origin - next);
        physical->shift(delta);
        motor.shift(delta);
        objects.scene.shift(delta);
        origin = next;
        for (auto& [key, tile] : resident) tile.place(origin);
        ++stats.originShifts;
    }
    void invalidate() {
        for (const auto c : town.changed()) {
            const Tile tile{0,c.x,c.z};
            if (running && running->tile == tile && worker.cancel()) ++stats.cancelled;
            if (pending && pending->request.tile == tile) { pending.reset(); ++stats.cancelled; }
            rejected.erase(tile);
            if (active.contains(c)) rebuilding.insert(c);
        }
    }
    void schedule() {
        stats.queued = 0;
        for (const auto& r : plan) {
            if (!missing(r)) continue;
            ++stats.queued;
            if (!running && (!pending || pending->request != r)) {
                if (ledger && r.collision) ledger->prefetch(r.tile.origin());
                play::Changes changes;
                if (options.interactive && r.interiors) {
                    if (ledger && !ledger->ready(r.tile.origin())) continue;
                    try { changes = town.snapshot(r.tile.origin()); }
                    catch (const std::exception& e) { reject(r,e.what()); continue; }
                }
                running = r;
                worker.start(r,std::move(changes));
            }
        }
    }
    void reject(const WorldRequest& r, std::string reason, std::optional<size_t> required = {}) {
        rejected[r.tile] = {r, required};
        stats.lastError = std::move(reason);
    }
    // First make room by retiring lower priority pages. Never evict the
    // player's collision to load a distant tile. Keep the previous version of
    // the requested tile until its replacement is complete.
    bool room(size_t bytes, const WorldRequest& req) {
        if (bytes > options.gpuBytes) return false;
        const auto key = req.tile;
        const size_t replaced = resident.contains(key) ? resident.at(key).bytes : 0;
        const auto fits = [&] { return stats.gpuBytes - replaced <= options.gpuBytes - bytes; };
        if (fits()) return true;
        auto keep = active;
        std::vector<Tile> evict;
        size_t freed = 0;
        for (size_t i = plan.size(); i-- > rank.at(key) + 1;) {
            const auto it = resident.find(plan[i].tile);
            if (it == resident.end()) continue;
            evict.push_back(it->first);
            if (it->second.region) keep.erase(it->first.origin());
            freed += it->second.bytes;
            if (stats.gpuBytes - replaced - freed <= options.gpuBytes - bytes) break;
        }
        if (stats.gpuBytes - replaced - freed > options.gpuBytes - bytes) return false;
        objects.sync(keep, origin, tick);
        for (auto tile : evict) {
            const auto& old = resident.at(tile);
            if (wanted(old.request)) reject(old.request, "Tile displaced by GPU budget", old.bytes);
            remove(tile);
        }
        return fits();
    }
    bool stageWalls(Product& p) {
        const auto& specs = p.tile.walls;
        if (!p.request.collision || specs.empty()) return true;
        const auto chunk = p.request.tile.origin();
        auto& r = p.staged;
        if (p.partitions.empty()) {
            // A change of detail can add, remove or reorder partitions. Keep
            // each unchanged one live until publication, including its page.
            const auto old = resident.find(p.request.tile);
            std::map<physics::WallKey,size_t> live;
            if (old != resident.end()) {
                const auto& walls = old->second.walls;
                for (size_t i=0; i<walls.size(); ++i) live.emplace(walls[i].wall->spec().key,i);
            }
            const auto offset = glm::vec3(corner(chunk)-origin);
            std::set<physics::WallKey> keys;
            for (const auto& s : specs) {
                if (!keys.insert(s.key).second) throw std::runtime_error("Duplicate wall in tile");
                if (display && options.renderPages) r.bytes += world::wallBytes(s);
                auto& part = p.partitions.emplace_back();
                if (auto it = live.find(s.key); it != live.end()) {
                    part.live = it->second;
                    const auto& wall = *old->second.walls[it->second].wall;
                    const auto& a = wall.spec();
                    if (a.size != s.size || a.rows != s.rows || a.columns != s.columns)
                        throw std::runtime_error("Incompatible live wall grid");
                    part.retain = a.material == s.material && a.fatigue == s.fatigue && a.secondary == s.secondary &&
                                  a.splitsPerStep == s.splitsPerStep && a.members == s.members && a.density == s.density && a.strength == s.strength && a.anchorStrength == s.anchorStrength &&
                                  a.maxDebris == s.maxDebris && a.base.rotation == glm::normalize(s.base.rotation) &&
                                  glm::distance(a.base.position, s.base.position+offset) < .001f;
                    if (!part.retain) part.state = wall.save();
                } else part.state = wallStore.load(chunk,s);
            }
        }
        while (r.walls.size() < specs.size()) {
            const size_t i = r.walls.size();
            const auto& part = p.partitions[i];
            if (!part.retain && display && options.renderPages) {
                const auto bytes = world::wallBytes(specs[i]);
                if (bytes > options.uploadBytes-stats.uploadedBytes) return false;
                r.walls.emplace_back().stage(*display,specs[i],part.state,options);
                stats.uploadedBytes += bytes;
            } else r.walls.emplace_back();
        }
        return true;
    }
    void publish(Product& p) {
        auto& r = p.staged;
        const auto tile = p.request.tile;
        const auto chunk = tile.origin();
        r.request = p.request;
        r.buildings = p.tile.buildings;
        r.interiors = p.tile.interiors;
        r.place(origin);
        if (r.request.collision) {
            if (!p.tile.collision) throw std::runtime_error("Missing cooked collision");
            if (region == 0) throw std::overflow_error("Physics region id exhausted");
            r.region = region++;
            motor.load(r.region, p.tile.collision, glm::vec3(corner(chunk) - origin));
        }
        try {
            for (size_t i=0; i<r.walls.size(); ++i) {
                auto& part = p.partitions[i];
                if (part.retain) continue;
                // A reconfigured wall can still be hit while its page uploads.
                if (part.live) part.state = resident.at(tile).walls[*part.live].wall->save();
                auto s = p.tile.walls[i];
                s.base.position += glm::vec3(corner(chunk)-origin);
                r.walls[i].wall = std::make_unique<physics::BreakableWall>(*physical,s,part.state);
            }
            if (r.region && !active.contains(chunk)) objects.activate(chunk, origin);
            if (!r.region && tile.level == 0 && active.contains(chunk)) {
                auto keep = active;
                keep.erase(chunk);
                objects.sync(keep, origin, tick);
            }
        } catch (...) {
            if (r.region) motor.unload(r.region);
            throw;
        }
        // Move retained bodies only once all fallible staging has succeeded.
        for (size_t i=0; i<p.partitions.size(); ++i) {
            const auto& part = p.partitions[i];
            if (part.retain) r.walls[i] = std::move(resident.at(tile).walls[*part.live]);
        }
        if (resident.contains(tile)) remove(tile);
        if (r.region) active.insert(chunk);
        if (p.tile.district) town.publish(std::move(p.tile.district));
        stats.gpuBytes += r.bytes;
        stats.buildings += r.buildings;
        stats.interiors += r.interiors;
        resident.emplace(tile, std::move(r));
        rejected.erase(tile);
        reconsider();
        ++stats.commits;
        stats.readyMilliseconds = std::max(stats.readyMilliseconds,
            std::chrono::duration<double, std::milli>(Clock::now() - p.dispatched).count());
    }
    void commit() {
        const auto start = Clock::now();
        const auto elapsed = [&] { return std::chrono::duration<double, std::milli>(Clock::now() - start).count(); };
        stats.readyMilliseconds = 0;
        stats.uploadedBytes = stats.commits = 0;
        for (;;) {
            if (!pending && running && worker.take(pending)) running.reset();
            schedule();
            if (!pending || stats.commits >= options.commitsPerFrame) break;
            auto& p = *pending;
            const auto req = p.request;
            if (ledger && req.collision && !ledger->ready(req.tile.origin())) {
                ledger->prefetch(req.tile.origin());
                break;
            }
            try {
                if (!p.error.empty()) throw std::runtime_error(p.error);
                size_t needed = p.tile.bytes();
                if (display && options.renderPages && req.collision) for (const auto& s : p.tile.walls) {
                    const auto bytes = world::wallBytes(s);
                    if (bytes > options.uploadBytes) throw std::runtime_error("Wall exceeds per-frame upload limit");
                    needed += bytes;
                }
                if (!p.next && !room(needed, req)) {
                    reject(req, "Tile exceeds world GPU budget", needed);
                    pending.reset();
                    if (elapsed() >= options.commitMilliseconds) break;
                    continue;
                }
                while (p.next < p.tile.pages.size()) {
                    auto& page = p.tile.pages[p.next];
                    const auto bytes = page.bytes();
                    if (bytes > options.uploadBytes) throw std::runtime_error("World page exceeds per-frame upload limit");
                    if (bytes > options.uploadBytes - stats.uploadedBytes ||
                        (stats.uploadedBytes && elapsed() >= options.commitMilliseconds)) break;
                    if (display) {
                        if (bytes > display->availableBytes()) throw std::runtime_error("Device memory budget exhausted");
                        auto placed = display->upload(page);
                        if (!placed) throw std::runtime_error("World display rejected page");
                        p.staged.pages.push_back(std::move(placed));
                    }
                    p.staged.bytes += bytes;
                    stats.uploadedBytes += bytes;
                    page = {};
                    ++p.next;
                }
                if (p.next < p.tile.pages.size() || !stageWalls(p)) break;
                publish(p);
            } catch (const std::exception& e) {
                reject(req, e.what());
            }
            pending.reset();
            if (elapsed() >= options.commitMilliseconds) break;
        }
        schedule();
        stats.tiles = resident.size();
        stats.simulationTiles = active.size();
        stats.rejected = rejected.size();
        stats.commitMilliseconds = elapsed();
    }
};

WorldRuntime::WorldRuntime(WorldOptions options, WorldDisplay* display, ledger::Ledger* ledger)
    : impl_(std::make_unique<Impl>(std::move(options), display, ledger)) {}
WorldRuntime::~WorldRuntime() = default;

void WorldRuntime::update(glm::dvec3 p, double dt, const character::Drive* input) {
    if (!(dt >= 0 && std::isfinite(dt))) throw std::invalid_argument("Invalid frame time");
    auto& m = *impl_;
    const auto focus = worldChunk(p);
    const auto velocity = m.started && dt > 0 ? (p - m.previous) / dt : glm::dvec3(0);
    if (!m.started || p != m.previous || velocity != m.speed) m.replan(p, velocity);
    m.previous = p;
    m.speed = velocity;
    m.started = true;
    ++m.tick;
    m.rebase(p, focus);
    if (m.ledger) m.ledger->follow(focus);
    m.invalidate();
    m.commit();
    if (ready(focus)) {
        m.objects.scene.animate(dt);
        if (input) m.motor.update(dt, *input);
        scene::simulate(m.objects.scene, *m.physical, dt);
        m.objects.sync(m.active, m.origin, m.tick);
    }
    // Round-robin changed pages so one moving fragment cannot monopolize
    // the entire per-frame upload budget.
    m.stats.pendingSplits = 0;
    auto& moving = m.moving;
    moving.clear();
    for (auto& [key,tile] : m.resident) for (auto& entry : tile.walls) {
        for (const auto& e : entry.wall->events()) if (!e.error.empty()) m.stats.lastError = e.error;
        m.stats.pendingSplits += entry.wall->pending();
        if (m.display && m.options.renderPages && (entry.wall->groups() || entry.revision!=entry.wall->revision() || entry.dirty))
            moving.emplace_back(&entry,glm::vec3(corner(key.origin())-m.origin));
    }
    for (size_t i=0; i<moving.size(); ++i) {
        m.wallCursor %= moving.size();
        auto [entry,offset] = moving[m.wallCursor];
        try {
            if (!entry->draw(*m.display,*m.physical,offset,m.options,m.stats)) break;
        } catch (const std::exception& e) {
            m.stats.lastError = e.what();
        }
        ++m.wallCursor;
    }
}
bool WorldRuntime::ready(world::ChunkPos chunk) const { return impl_->active.contains(chunk); }
bool WorldRuntime::settled() const {
    return impl_->started && !impl_->town.pending() && !impl_->stats.queued && !impl_->pending && !impl_->running;
}
void WorldRuntime::retry() {
    impl_->rejected.clear();
    impl_->stats.rejected = 0;
    impl_->stats.lastError.clear();
    impl_->schedule();
}
const WorldStats& WorldRuntime::stats() const { return impl_->stats; }
glm::dvec3 WorldRuntime::origin() const { return impl_->origin; }
scene::Registry& WorldRuntime::scene() { return impl_->objects.scene; }
play::Town& WorldRuntime::town() { return impl_->town; }
character::Motor& WorldRuntime::motor() { return impl_->motor; }
std::shared_ptr<physics::World> WorldRuntime::physics() const { return impl_->physical; }
std::vector<physics::WallKey> WorldRuntime::walls() const {
    std::vector<physics::WallKey> out;
    for (const auto& [_,tile] : impl_->resident)
        for (const auto& entry : tile.walls) out.push_back(entry.wall->spec().key);
    std::ranges::sort(out);
    return out;
}
physics::BreakableWall* WorldRuntime::wall(physics::WallKey key) {
    for (auto& [_,tile] : impl_->resident)
        for (auto& entry : tile.walls) if (entry.wall->spec().key == key) return entry.wall.get();
    return nullptr;
}
scene::Entity WorldRuntime::spawn(scene::PersistentId id, glm::dvec3 p, WorldObject obj) {
    return impl_->objects.spawn(id, p, std::move(obj), impl_->origin);
}
void WorldRuntime::erase(scene::Entity e) { impl_->objects.erase(e); }
uint64_t WorldRuntime::save(const std::filesystem::path& head, const std::function<std::string(const ledger::Table&)>& compose) {
    auto& m = *impl_;
    if (!m.ledger) throw std::logic_error("A world save requires a ledger");
    m.objects.sync(m.active, m.origin, m.tick, true);
    for (auto& [key,tile] : m.resident)
        for (auto& entry : tile.walls) m.wallStore.store(key.origin(),entry,m.tick);
    return m.ledger->save(head, compose);
}
} // namespace be
