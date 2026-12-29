#include "Runtime/Town.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <memory_resource>
#include <queue>
#include <sstream>
#include <stdexcept>
#include <utility>
#include <unordered_map>

namespace be::play {
namespace {
constexpr int32_t Record = 0x42545731;
using Key = std::pair<int32_t,int32_t>;
Key key(world::ChunkPos c) { return {c.x,c.z}; }
bool valid(State s) {
    return s.items >= 0 && s.items <= 65535 && !(s.locked && (s.open || s.broken)) && (!s.broken || s.open);
}
double distance2(glm::dvec3 a, glm::dvec3 b) { return glm::dot(a-b,a-b); }
} // namespace
Changes Town::snapshot(world::ChunkPos c) {
    if (!book_) {
        const auto it = memory_.find(key(c));
        return it == memory_.end() ? Changes{} : it->second;
    }
    Changes result;
    book_->each(c, Record, [&](const ledger::Key& k, const ledger::Record& r) {
        std::istringstream in(r.data);
        State s;
        if (!(in >> s.open >> s.locked >> s.broken >> s.items) || in.peek() != EOF || !valid(s))
            throw std::runtime_error("Invalid building change");
        result[uint32_t(k.a) | (uint64_t(uint32_t(k.b)) << 32)] = s;
    });
    return result;
}
void Town::store(Key k, Id id, State s) {
    if (book_) {
        const ledger::Key at{{{k.first,k.second},0,0}, Record, std::bit_cast<int32_t>(uint32_t(id)),
                             std::bit_cast<int32_t>(uint32_t(id >> 32)),0};
        std::ostringstream out;
        out << s.open << ' ' << s.locked << ' ' << s.broken << ' ' << s.items;
        book_->put(at,out.str(),int64_t(revision_+1));
    } else memory_[k][id] = s;
}
void Town::publish(std::shared_ptr<District> d) {
    const auto k = key(d->chunk);
    retire(d->chunk);
    for (size_t i=0; i<d->features.size(); ++i) index_[d->features[i].id] = {k,i};
    tiles_[k] = std::move(d);
    rebuild_ = true;
    ++revision_;
}
void Town::retire(world::ChunkPos c) {
    auto it = tiles_.find(key(c));
    if (it == tiles_.end()) return;
    for (const auto& f : it->second->features) index_.erase(f.id);
    tiles_.erase(it);
    rebuild_ = true;
    ++revision_;
}
std::vector<world::ChunkPos> Town::changed() {
    std::vector<world::ChunkPos> out;
    for (auto [x,z] : dirty_) out.push_back({x,z});
    dirty_.clear();
    return out;
}
const Feature* Town::find(Id id) const {
    auto it = index_.find(id);
    if (it == index_.end()) return nullptr;
    const auto& [k,i] = it->second;
    return &tiles_.at(k)->features.at(i);
}
std::optional<Id> Town::select(glm::dvec3 eye, glm::dvec3 direction, double reach) const {
    if (!(glm::length(direction)>0 && reach>0 && std::isfinite(reach))) return {};
    direction = glm::normalize(direction);
    std::optional<Id> hit;
    for (const auto& [k,d] : tiles_) for (const auto& f : d->features) {
        if (f.state.broken || distance2(eye,f.center) > std::pow(reach+glm::length(f.half),2)) continue;
        const auto local = [&](glm::dvec3 v) {
            return glm::dvec3(v.x*f.turn.x-v.z*f.turn.y,v.y,v.x*f.turn.y+v.z*f.turn.x);
        };
        auto v = local(direction), a = local(eye-f.center);
        double near = 0, far = reach;
        for (int i=0; i<3; ++i) {
            if (std::abs(v[i]) < 1e-9) {
                if (std::abs(a[i])>f.half[i]) far=-1;
                continue;
            }
            double l=(-f.half[i]-a[i])/v[i], h=(f.half[i]-a[i])/v[i];
            near=std::max(near,std::min(l,h));
            far=std::min(far,std::max(l,h));
        }
        if (near<=far) { reach=near; hit=f.id; }
    }
    return hit;
}
bool Town::restore(Id id, State state) {
    if (!valid(state) || !index_.contains(id)) return false;
    const auto [k,i] = index_.at(id);
    auto& f = tiles_.at(k)->features[i];
    if (state == f.state) return true;
    store(k,id,state);
    // A pending geometry job carries the whole snapshot. Replace it even
    // for inventory edits, or a late publish could refill a searched drawer.
    dirty_.insert(k);
    f.state=state;
    ++revision_;
    return true;
}
bool Town::act(Id id, Action a, inventory::Item* hand, int type, int limit, Id source) {
    const auto* f = find(id);
    if (!f || f->state.broken) return false;
    auto s = f->state;
    if (f->kind==Kind::Prop && a!=Action::Break) return false;
    switch (a) {
        case Action::Open: if (s.open || s.locked) return false; s.open=true; break;
        case Action::Close: if (!s.open) return false; s.open=false; break;
        case Action::Lock: if (s.open || s.locked) return false; s.locked=true; break;
        case Action::Unlock: if (!s.locked) return false; s.locked=false; break;
        case Action::Break: s.broken=s.open=true; s.locked=false; break;
        case Action::Take:
        case Action::Store:
            if (f->kind!=Kind::Storage || !s.open || !hand || type<0 || limit<1) return false;
            if (a==Action::Take) {
                if (!s.items || (!hand->empty() && (hand->type!=type || hand->count>=limit))) return false;
                --s.items;
            } else {
                if (hand->empty() || hand->type!=type || hand->state || !hand->contents.empty() || s.items==65535) return false;
                ++s.items;
            }
            break;
        default: return false;
    }
    if (!restore(id,s)) return false;
    if (a==Action::Take) {
        if (hand->empty()) *hand=inventory::Item{type,1,0,{}};
        else ++hand->count;
    }
    if (a==Action::Store && --hand->count==0) *hand={};
    events_.push_back({id,a,f->center,a==Action::Break ? 60.f : 20.f,source});
    return true;
}
std::vector<Event> Town::events() { return std::exchange(events_,{}); }
const Navigation& Town::navigation() {
    if (rebuild_) {
        std::vector<std::shared_ptr<District>> list;
        list.reserve(tiles_.size());
        for (auto& [k,d] : tiles_) list.push_back(d);
        navigation_.rebuild(list);
        rebuild_=false;
    }
    return navigation_;
}
Route Town::route(glm::dvec3 a, glm::dvec3 b, bool doors, std::span<const Obstacle> obstacles) {
    auto result=navigation().path(a,b,[&](Id id) {
        auto f=find(id);
        return f && !f->state.locked && (doors || f->state.open);
    },obstacles);
    result.revision=revision_;
    return result;
}

uint32_t District::node(glm::dvec3 p, Area area, Id gate) {
    nodes.push_back({{p,area,gate},{}});
    return uint32_t(nodes.size()-1);
}
void District::link(uint32_t a, uint32_t b) {
    if (a==b) return;
    nodes.at(a).links.push_back(b);
    nodes.at(b).links.push_back(a);
}

void Navigation::rebuild(const std::vector<std::shared_ptr<District>>& tiles) {
    nodes_.clear();
    spatial_.clear();
    links_.clear();
    size_t total=0;
    for (const auto& tile : tiles) total+=tile->nodes.size();
    nodes_.reserve(total);
    for (const auto& tile : tiles)
        for (const auto& n : tile->nodes) nodes_.push_back({n,0,n.links.size()});
    std::vector<std::pair<uint32_t,uint32_t>> joins;
    // Roads are sampled independently on either side of a chunk boundary.
    // Join nearby samples and project each entrance onto its closest street.
    std::map<Cell,std::vector<uint32_t>> cells;
    const auto cell=[](glm::dvec3 p) -> Cell { return {int64_t(std::floor(p.x/6)),int64_t(std::floor(p.z/6))}; };
    for (uint32_t i=0; i<nodes_.size(); ++i) {
        const auto p=nodes_[i].position;
        if (!(glm::length(p)<1e14)) throw std::invalid_argument("Invalid navigation point");
        if (nodes_[i].area==Area::Street) cells[cell(p)].push_back(i);
        spatial_[{int64_t(std::floor(p.x/16)),int64_t(std::floor(p.z/16))}].push_back(i);
    }
    for (uint32_t i=0; i<nodes_.size(); ++i) {
        const auto& n=nodes_[i];
        const bool street=n.area==Area::Street;
        if (!street && n.area!=Area::Entry) continue;
        auto connect=[&](uint32_t j) {
            joins.emplace_back(i,j);
            ++nodes_[i].count;
            ++nodes_[j].count;
        };
        const auto [x,z]=cell(n.position);
        const int radius=street?1:4;
        double best=24.*24.;
        uint32_t closest=i;
        for(int a=-radius;a<=radius;++a) for(int b=-radius;b<=radius;++b) {
            auto group=cells.find({x+a,z+b});
            if(group==cells.end())continue;
            for(auto j:group->second) {
                if (street && j>=i) continue;
                const auto delta=n.position-nodes_[j].position;
                const auto d=glm::dot(delta,delta);
                if (street ? d>36 : d>=best) continue;
                if (std::abs(delta.y) > .5 + .35 * std::sqrt(d)) continue;
                if (street) connect(j);
                else { best=d; closest=j; }
            }
        }
        if (closest!=i) connect(closest);
    }
    // Assign each node one contiguous range, then append boundary joins
    // after the local links, preserving the discovery order for tied routes.
    size_t edges=0;
    for (auto& n : nodes_) {
        n.first=edges;
        edges+=n.count;
        n.count=0;
    }
    links_.resize(edges);
    auto append=[&](uint32_t i, uint32_t j) {
        auto& n=nodes_[i];
        links_[n.first+n.count++]=j;
    };
    uint32_t index=0;
    for (const auto& tile : tiles) {
        const auto base=index;
        for (const auto& n : tile->nodes) {
            for (auto j : n.links) append(index,base+j);
            ++index;
        }
    }
    for (auto [i,j] : joins) {
        append(i,j);
        append(j,i);
    }
}
Route Navigation::path(glm::dvec3 from, glm::dvec3 to, const std::function<bool(Id)>& passable,
                       std::span<const Obstacle> obstacles) const {
    const auto nearest=[&](glm::dvec3 p) {
        double best=24.*24.;
        uint32_t found=UINT32_MAX;
        if (!(glm::length(p)<1e14)) return found;
        const auto x=int64_t(std::floor(p.x/16)), z=int64_t(std::floor(p.z/16));
        // A candidate must lie within 24 m, including across a negative
        // cell boundary. Break ties in the original stable node order.
        // Try the containing cell first to tighten the distance bound
        // before searching neighbouring buckets.
        constexpr int offsets[]{0,-1,1,-2,2};
        const auto q=glm::dvec2(p.x,p.z);
        for(int dx:offsets) for(int dz:offsets) {
            const auto lo=glm::dvec2(x+dx,z+dz)*16.;
            auto delta=q-glm::clamp(q,lo,lo+16.);
            if(glm::dot(delta,delta)>best) continue;
            auto group=spatial_.find({x+dx,z+dz});
            if (group==spatial_.end()) continue;
            for (auto i:group->second) {
                const auto& n=nodes_[i];
                const auto dy=p.y-n.position.y;
                const auto d=distance2(p,n.position)+8*dy*dy;
                if (d>best || (d==best && (found==UINT32_MAX || i>=found))) continue;
                if (n.gate && !passable(n.gate)) continue;
                best=d;
                found=i;
            }
        }
        return found;
    };
    const auto start=nearest(from), end=nearest(to);
    if (start==UINT32_MAX || end==UINT32_MAX) return {};
    const auto blocked=[&](glm::dvec3 p,glm::dvec3 q) {
        const auto v=q-p;
        for (const auto& o:obstacles) {
            const double t=std::clamp(glm::dot(o.center-p,v)/std::max(1e-8,glm::dot(v,v)),0.,1.);
            if (distance2(o.center,p+t*v)<o.radius*o.radius) return true;
        }
        return false;
    };
    using Pair=std::pair<double,uint32_t>;
    // Common short routes fit on the stack. Longer searches grow with the
    // visited region, without sharing state between concurrent searches.
    alignas(std::max_align_t) std::byte local[4096];
    std::pmr::monotonic_buffer_resource memory(local,sizeof(local));
    std::priority_queue<Pair,std::pmr::vector<Pair>,std::greater<>> open(&memory);
    struct Visit { double cost; uint32_t parent; };
    std::pmr::unordered_map<uint32_t,Visit> seen(&memory);
    seen.reserve(64);
    seen.emplace(start,Visit{0,UINT32_MAX});
    open.emplace(0,start);
    while (!open.empty()) {
        const auto [rank,i]=open.top();
        open.pop();
        const auto& n=nodes_[i];
        const double cost=seen.at(i).cost;
        if (i==end) {
            Route r;
            r.length=cost;
            for (auto k=i;k!=UINT32_MAX;k=seen.at(k).parent) r.steps.push_back(nodes_[k]);
            std::reverse(r.steps.begin(),r.steps.end());
            return r;
        }
        if (rank>cost+glm::distance(n.position,nodes_[end].position)+1e-6) continue;
        for (auto j:std::span(links_).subspan(n.first,n.count)) {
            const auto& next=nodes_.at(j);
            const double candidate=cost+glm::distance(n.position,next.position);
            if (auto it=seen.find(j);it!=seen.end() && candidate>=it->second.cost) continue;
            if ((next.gate && !passable(next.gate)) || blocked(n.position,next.position)) continue;
            seen.insert_or_assign(j,Visit{candidate,i});
            open.emplace(candidate+glm::distance(next.position,nodes_[end].position),j);
        }
    }
    return {};
}
} // namespace be::play
