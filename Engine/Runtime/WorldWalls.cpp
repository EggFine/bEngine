#include "Runtime/WorldWalls.hpp"
#include <bit>
#include <cmath>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>

namespace be::world {
namespace {
using namespace physics;
ledger::Key location(ChunkPos chunk, WallKey key) {
    if (key.floor < 0 || key.floor > 65535 || key.source < 0 || key.source > 65535)
        throw std::invalid_argument("Wall index outside the save format");
    return {{chunk,0,0}, 0x42455731, std::bit_cast<int32_t>(uint32_t(key.building)),
            std::bit_cast<int32_t>(uint32_t(key.building >> 32)),
            std::bit_cast<int32_t>((uint32_t(key.floor) << 16) | uint32_t(key.source))};
}

} // namespace

std::string encodeWall(const WallSpec& spec, const WallState& state) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::setprecision(std::numeric_limits<float>::max_digits10);
    auto vector = [&](glm::vec3 v) { out << ' ' << v.x << ' ' << v.y << ' ' << v.z; };
    auto indices = [&](const auto& list) {
        out << ' ' << list.size();
        for (auto i : list) out << ' ' << i;
    };
    out << "2 " << spec.columns << ' ' << spec.rows << ' ' << state.serial;
    vector(spec.size);
    indices(state.broken);
    out << ' ' << state.strengths.size();
    for (auto [i,value] : state.strengths) out << ' ' << i << ' ' << value;
    out << ' ' << state.debris.size();
    for (const auto& d : state.debris) {
        indices(d.cells);
        vector(d.pose.position);
        const auto q = d.pose.rotation;
        out << ' ' << q.w << ' ' << q.x << ' ' << q.y << ' ' << q.z;
        vector(d.velocity);
        vector(d.spin);
        out << ' ' << d.asleep;
    }
    out << ' ' << state.queued.size();
    for (const auto& impact : state.queued) {
        out << ' ' << impact.serial;
        vector(impact.point);
        vector(impact.impulse);
    }
    out << ' ' << state.damage.size();
    for (auto [id,value] : state.damage) out << ' ' << id << ' ' << value;
    out << ' ' << state.pending.size();
    for (const auto& p : state.pending) {
        out << ' ' << p.source;
        indices(p.bonds);
    }
    out << ' ' << state.members.size();
    for (const auto& m : state.members) {
        out << ' ' << m.tag << ' ' << m.released << ' ' << m.asleep;
        vector(m.pose.position);
        const auto& q = m.pose.rotation;
        out << ' ' << q.w << ' ' << q.x << ' ' << q.y << ' ' << q.z;
        vector(m.velocity);
        vector(m.spin);
    }
    if (!out) throw std::runtime_error("Cannot serialize breakable wall");
    return out.str();
}

WallState decodeWall(const WallSpec& spec, const std::string& text) {
    std::istringstream in(text);
    in.imbue(std::locale::classic());
    auto check = [&](bool valid) {
        if (!valid || !in) throw std::runtime_error("Invalid or incompatible wall record");
    };
    auto vector = [&](glm::vec3& v) { in >> v.x >> v.y >> v.z; };
    auto count = [&](size_t limit) {
        size_t n{};
        in >> n;
        check(n <= limit);
        return n;
    };
    auto indices = [&](auto& list, size_t limit) {
        list.resize(count(limit));
        for (auto& i : list) in >> i;
    };
    WallState state;
    unsigned version{}, columns{}, rows{};
    glm::vec3 size{};
    in >> version >> columns >> rows >> state.serial;
    vector(size);
    check((version == 1 || version == 2) && columns == spec.columns && rows == spec.rows && size == spec.size && columns*rows <= 1024);
    const auto n = columns*rows;
    indices(state.broken, 2*n+2);
    state.strengths.resize(count(2*n+2));
    for (auto& [i,value] : state.strengths) in >> i >> value;
    state.debris.resize(count(n));
    size_t remaining = n;
    for (auto& d : state.debris) {
        indices(d.cells, remaining);
        remaining -= d.cells.size();
        vector(d.pose.position);
        auto& q = d.pose.rotation;
        in >> q.w >> q.x >> q.y >> q.z;
        vector(d.velocity);
        vector(d.spin);
        in >> d.asleep;
    }
    state.queued.resize(count(text.size()/12));
    for (auto& impact : state.queued) {
        in >> impact.serial;
        vector(impact.point);
        vector(impact.impulse);
    }
    if (version == 2) {
        state.damage.resize(count(2*n+2));
        for (auto& [id,value] : state.damage) {
            in >> id >> value;
            check(id < 2*n+2 && value > 0 && value < 1);
        }
        state.pending.resize(count(state.debris.size()));
        size_t seams = 2*n+2;
        for (auto& p : state.pending) {
            in >> p.source;
            indices(p.bonds,seams);
            check(p.source<n && !p.bonds.empty());
            seams -= p.bonds.size();
        }
        state.members.resize(count(1024));
        check(state.members.size()==spec.members.size());
        for (auto& m : state.members) {
            in >> m.tag >> m.released >> m.asleep;
            vector(m.pose.position);
            auto& q=m.pose.rotation;
            in >> q.w >> q.x >> q.y >> q.z;
            check(glm::length(q)>0 && std::isfinite(glm::length(q)));
            vector(m.velocity);
            vector(m.spin);
        }
    }
    check(in.rdbuf()->sgetc() == std::char_traits<char>::eof());
    return state;
}
physics::WallState WallStore::load(ChunkPos chunk, const WallSpec& s) const {
    const auto key = location(chunk, s.key);
    WallState state;
    if (ledger_) {
        if (auto record = ledger_->find(key)) state = decodeWall(s, record->data);
    } else if (auto it = memory_.find(key); it != memory_.end()) state = decodeWall(s, it->second);
    return state;
}

void WallStore::store(ChunkPos chunk, const ResidentWall& live, int64_t tick) {
    const auto& s = live.wall->spec();
    auto state = live.wall->save();
    if (!state.serial && state.broken.empty() && state.strengths.empty() && state.damage.empty() && state.pending.empty()) return;
    const auto key = location(chunk, s.key);
    auto bytes = encodeWall(s, state);
    if (ledger_) ledger_->put(key, std::move(bytes), tick);
    else memory_[key] = std::move(bytes);
}

size_t wallBytes(const WallSpec& s) {
    return (size_t(s.columns)*s.rows+s.members.size())*(24*sizeof(Vertex)+36*sizeof(uint32_t))+sizeof(DrawRange);
}

static std::unique_ptr<ResidentPage> upload(WorldDisplay& display, const WallSpec& s, glm::vec3 origin,
                                            const WorldOptions& options, std::span<const WallPiece> pieces,
                                            std::span<const Pose> members, std::span<const float> damage) {
    if (wallBytes(s) > display.availableBytes()) throw std::runtime_error("Wall device memory budget exhausted");
    WorldPage mesh;
    const auto pitch = s.cellSize();
    const auto brick = s.debrisSize();
    mesh.vertices.reserve((pieces.size()+members.size())*24);
    mesh.indices.reserve((pieces.size()+members.size())*36);
    DrawRange draw{};
    draw.material = options.materials.buildings[size_t(building::kit::Surface::Plaster)];
    draw.center = origin;
    draw.placement = {1,0};
    draw.originHeight.w = -1;
    draw.drawDistance = options.detailDistance + 128;
    const auto box = [&](const Pose& p, glm::vec3 size, float wear) {
        draw.radius = std::max(draw.radius, glm::distance(p.position,origin)+glm::length(size)*.5f);
        for (int axis=0; axis<3; ++axis) for (int sign : {-1,1}) {
            glm::vec3 u{},v{},n{};
            u[(axis+1)%3]=1; v[(axis+2)%3]=float(sign); n[axis]=float(sign);
            auto first=uint32_t(mesh.vertices.size());
            for (int y : {-1,1}) for (int x : {-1,1}) {
                const auto local=(n+u*float(x)+v*float(y))*(size*.5f);
                const glm::vec2 uv{glm::dot(local,u),glm::dot(local,v)};
                mesh.vertices.push_back({p.position+p.rotation*local,p.rotation*n,glm::vec4(glm::vec3(1-.45f*wear),1),uv,{p.rotation*u,1},{-1,-1}});
            }
            for (auto i : {0,1,2,1,3,2}) mesh.indices.push_back(first+i);
        }
    };
    for (const auto& piece : pieces) box(piece.pose,piece.attached ? pitch : brick,damage[piece.cell]);
    for (size_t i=0; i<members.size(); ++i) box(members[i],s.members[i].size,.35f);
    draw.indexCount=uint32_t(mesh.indices.size());
    mesh.parts.push_back(draw);
    auto next=display.upload(mesh);
    if (!next) throw std::runtime_error("Wall display rejected page");
    return next;
}

// Prepare a tile-local page without inserting any live colliders. A cancelled
// upload can be discarded, even if staging spans several simulation steps.
void ResidentWall::stage(WorldDisplay& display, const WallSpec& s, const WallState& state, const WorldOptions& options) {
    s.cellSize(); // Validate the grid before reserving memory.
    const auto rotation = glm::normalize(s.base.rotation);
    std::vector<WallPiece> pieces(size_t(s.columns)*s.rows);
    for (uint16_t i=0; i<pieces.size(); ++i)
        pieces[i] = {i,Id::None,{s.base.position+rotation*s.cellCentre(i),rotation},true};
    for (const auto& d : state.debris) {
        if (d.cells.empty()) throw std::runtime_error("Empty wall fragment");
        glm::vec3 centre{};
        for (auto i : d.cells) centre += s.cellCentre(i);
        centre /= float(d.cells.size());
        const auto q = rotation*glm::normalize(d.pose.rotation);
        const auto position = s.base.position+rotation*d.pose.position;
        visible.push_back({position,q});
        for (auto i : d.cells)
            pieces[i] = {i,Id::None,{position+q*(s.cellCentre(i)-centre),q},false};
    }
    for (size_t i=0; i<s.members.size(); ++i) {
        const auto local = !state.members.empty() && state.members.at(i).released
            ? state.members[i].pose : Pose{s.members[i].centre};
        members.push_back({s.base.position+rotation*local.position,rotation*glm::normalize(local.rotation)});
    }
    std::vector<float> damage(pieces.size());
    // Saved bonds are numbered right, then up, at each cell.
    std::map<uint16_t,float> values(state.damage.begin(),state.damage.end());
    uint16_t seam=0;
    for (uint16_t i=0; i<pieces.size(); ++i) {
        const auto apply=[&](size_t other){
            if (auto it=values.find(seam++); it!=values.end()) {
                damage[i]=std::max(damage[i],it->second);
                damage[other]=std::max(damage[other],it->second);
            }
        };
        if ((i+1)%s.columns) apply(i+1);
        if (i+s.columns<pieces.size()) apply(i+s.columns);
    }
    page = upload(display,s,s.base.position,options,pieces,members,damage);
}

bool ResidentWall::draw(WorldDisplay& display, const physics::World& world, glm::vec3 offset,
                        const WorldOptions& options, WorldStats& stats) {
    // Groups only append. Avoid expanding the full grid for a sleeping wall.
    // Keep dirty set across a deferred or failed upload, even after sleep.
    const auto groups = wall->groups();
    if (visible.size()!=groups) {
        visible.resize(groups);
        dirty = true;
    }
    for (unsigned i=0; i<groups; ++i) {
        auto p = world.pose(wall->groupBody(i));
        p.position -= offset;
        if (visible[i].position!=p.position || visible[i].rotation!=p.rotation) dirty = true;
        visible[i] = p;
    }
    for (unsigned i=0; i<members.size(); ++i) {
        auto p=world.pose(wall->memberBody(i));
        p.position-=offset;
        if (p.position!=members[i].position || p.rotation!=members[i].rotation) dirty=true;
        members[i]=p;
    }
    if (revision!=wall->revision()) dirty=true;
    if (!dirty) return true;
    const auto& s = wall->spec();
    const auto bytes = wallBytes(s);
    if (bytes > options.uploadBytes-stats.uploadedBytes) return false;
    auto current = wall->pieces();
    for (auto& piece : current) piece.pose.position -= offset;
    std::vector<float> damage(current.size());
    for (const auto& bond : wall->bonds()) if (bond.b!=Foundation && bond.damage<1) {
        damage[bond.a]=std::max(damage[bond.a],bond.damage);
        damage[bond.b]=std::max(damage[bond.b],bond.damage);
    }
    auto next = upload(display,s,s.base.position-offset,options,current,members,damage);
    next->place(offset);
    revision = wall->revision();
    dirty = false;
    page = std::move(next);
    stats.uploadedBytes += bytes;
    return true;
}
} // namespace be::world
