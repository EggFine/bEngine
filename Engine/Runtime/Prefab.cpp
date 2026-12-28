#include "Runtime/Prefab.hpp"
#include "Assets/Pack.hpp"
#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>

namespace be::play {
namespace {
bool finite(glm::vec3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
void release(scene::Registry& registry, const std::vector<scene::Entity>& nodes) {
    for (auto e:nodes) if (registry.alive(e)) registry.destroy(e);
}
}
void Prefab::validate() const {
    if (materials.empty() || materials.size()>4096 || parts.size()>65536) throw std::invalid_argument("Prefab size");
    for (const auto& s:materials) {
        if (!finite(s.color) || glm::any(glm::lessThan(s.color,glm::vec3(0))) || glm::any(glm::greaterThan(s.color,glm::vec3(1))) ||
            !(s.roughness>=0 && s.roughness<=1 && s.metallic>=0 && s.metallic<=1 && s.emission>=0 && s.emission<=128))
            throw std::invalid_argument("Invalid surface");
    }
    for (size_t k=0;k<parts.size();++k) {
        const auto& p=parts[k];
        const auto& t=p.transform;
        if (p.parent < -1 || p.parent>=int(k) || p.material>=materials.size() ||
            p.body < -1 || p.body>int(physics::Motion::Free) || (p.body>=0 && p.parent!=-1) ||
            !finite(t.position) || !finite(t.scale) || glm::any(glm::lessThanEqual(t.scale,glm::vec3(0))) ||
            !(std::abs(glm::length(t.rotation)-1)<.001f && p.intensity>=0 && std::isfinite(p.intensity) &&
              p.radius>0 && std::isfinite(p.radius))) throw std::invalid_argument("Invalid prefab part");
        for(auto& path:{p.mesh,p.sound}) if (!path.empty()) (void)assets::assetName(path);
    }
}
std::string Prefab::text() const {
    validate();
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::setprecision(9) << "BEPREFAB 1 " << materials.size() << ' ' << parts.size() << '\n';
    auto vec=[&](auto a) { out << ' ' << a.x << ' ' << a.y << ' ' << a.z; };
    for (auto& s:materials) {
        out << "surface " << std::quoted(s.name);
        vec(s.color);
        out << ' ' << s.roughness << ' ' << s.metallic << ' ' << s.emission << '\n';
    }
    for (auto& p:parts) {
        out << "part " << std::quoted(p.name) << ' ' << p.parent << ' ' << p.material;
        auto& t=p.transform;
        vec(t.position); vec(t.rotation); out << ' ' << t.rotation.w; vec(t.scale);
        out << ' ' << std::quoted(p.mesh) << ' ' << std::quoted(p.sound) << ' ' << p.intensity
            << ' ' << p.radius << ' ' << p.body << ' ' << p.visible << '\n';
    }
    return out.str();
}
Prefab Prefab::parse(std::string_view bytes) {
    Prefab result;
    std::istringstream in{std::string(bytes)};
    in.imbue(std::locale::classic());
    std::string tag;
    size_t nm{},np{};
    int version{};
    auto expect=[&](bool ok) { if (!ok) throw std::invalid_argument("Invalid BEPREFAB file"); };
    expect(in>>tag>>version>>nm>>np && tag=="BEPREFAB" && version==1 && nm<=4096 && np<=65536);
    auto vec=[&](auto& a){ in>>a.x>>a.y>>a.z; };
    result.materials.resize(nm);
    for (auto& s:result.materials) {
        expect(in>>tag>>std::quoted(s.name) && tag=="surface");
        vec(s.color);
        in>>s.roughness>>s.metallic>>s.emission;
    }
    result.parts.resize(np);
    for (auto& p:result.parts) {
        expect(in>>tag>>std::quoted(p.name)>>p.parent>>p.material && tag=="part");
        auto& t=p.transform;
        vec(t.position); vec(t.rotation); in>>t.rotation.w; vec(t.scale);
        in>>std::quoted(p.mesh)>>std::quoted(p.sound)>>p.intensity>>p.radius>>p.body>>p.visible;
    }
    expect(!in.fail());
    in>>std::ws;
    expect(in.eof());
    result.validate();
    return result;
}
PrefabPreview::PrefabPreview(const Prefab& p,AssetManager& assets) {
    physics::Body ground;
    ground.motion=physics::Motion::Fixed;
    ground.position.y=-.25f;
    ground.shape=physics::Shape::box({100,.25,100});
    world->add(ground);
    // The editor draws the oriented collider or mesh bounds as a proxy.
    auto layout=p;
    for(auto& part:layout.parts) { part.mesh.clear(); part.sound.clear(); }
    nodes=layout.instantiate(scene,assets,{},world);
}
void registerPrefabs(AssetManager& manager) {
    manager.loader<Prefab>([](const AssetSource& src) {
        const auto raw=src.read();
        auto p=Prefab::parse(raw);
        const auto n=raw.size()+p.parts.size()*sizeof(Part)+p.materials.size()*sizeof(Surface);
        return Decoded<Prefab>{std::move(p),n};
    });
}
std::vector<scene::Entity> Prefab::instantiate(scene::Registry& r, AssetManager& a, scene::Entity mount,
                                              const std::shared_ptr<physics::World>& physics) const {
    validate();
    if (mount && !r.alive(mount)) throw std::invalid_argument("Missing prefab mount");
    std::vector<scene::Entity> nodes;
    nodes.reserve(parts.size());
    try {
        for (auto& p:parts) {
            const auto& s=materials[p.material];
            auto parent=p.parent<0?mount:nodes[p.parent];
            auto t=p.transform;
            // Bodies are scene roots. Bake the mount pose once on spawn.
            if (p.body>=0 && parent) {
                if (r.parent(parent)) throw std::invalid_argument("Body mount must be a root");
                const auto m=r.local(parent);
                t.position=m.position+m.rotation*(m.scale*t.position);
                t.scale*=m.scale;
                t.rotation=m.rotation*t.rotation;
                parent={};
            }
            auto e=r.create(0,t,parent);
            nodes.push_back(e);
            r.emplace<Appearance>(e,s,p.name,p.visible);
            if(p.intensity>0) r.emplace<scene::Light>(e,s.color,p.intensity,p.radius);
            if(!p.mesh.empty()) r.emplace<scene::MeshRenderer>(e,a.loadAsync<Mesh>(p.mesh),s.color,p.visible);
            if(!p.sound.empty()) r.emplace<scene::AudioSource>(e,a.loadAsync<audio::Clip>(p.sound));
            if (p.body>=0) {
                if (!physics) throw std::invalid_argument("Prefab body needs physics");
                physics::Body b;
                b.shape=physics::Shape::box(t.scale*.5f);
                b.motion=physics::Motion(p.body);
                scene::bindBody(r,e,physics,b);
            }
        }
    } catch (...) { release(r,nodes); throw; }
    return nodes;
}
bool Instance::refresh(scene::Registry& r,AssetManager& a,scene::Entity mount,const AssetHandle<Prefab>& h,
                       const std::shared_ptr<physics::World>& physics) {
    auto next=h.snapshot();
    if (!next || next==source_) return false;
    auto nodes=next->instantiate(r,a,mount,physics);
    clear(r);
    nodes_=std::move(nodes);
    source_=std::move(next);
    return true;
}
void Instance::clear(scene::Registry& r) {
    release(r,nodes_);
    nodes_.clear();
    source_.reset();
}
} // namespace be::play
