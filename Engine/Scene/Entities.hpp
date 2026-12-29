#pragma once
#include "Assets/AssetManager.hpp"
#include "Audio/Clip.hpp"
#include "Modules/World/Coord.hpp"
#include "Renderer/Layer3D.hpp"
#include "Renderer/SceneView.hpp"
#include <compare>
#include <map>
#include <memory>
#include <stdexcept>
#include <type_traits>
#include <unordered_map>

namespace be::scene {

// A process-local handle. Reusing a slot, even in another scene, cannot
// resurrect the previous handle. Only PersistentId goes into save files.
struct Entity {
    uint32_t slot{};
    uint64_t generation{};
    auto operator<=>(const Entity&) const = default;
    explicit operator bool() const { return generation != 0; }
};
using PersistentId = uint64_t;

struct Transform {
    glm::vec3 position{};
    glm::quat rotation{1, 0, 0, 0};
    glm::vec3 scale{1};
    glm::mat4 matrix() const;
};
struct MeshRenderer {
    AssetHandle<Mesh> mesh;
    glm::vec3 tint{1};
    bool visible = true;
};
struct Light {
    glm::vec3 color{1};
    float intensity = 1, radius = 10;
};
struct AudioSource {
    AssetHandle<audio::Clip> clip;
    float gain = 1;
    bool loop = true;
};
struct Animator {
    double time{};
    float speed = 1;
    bool paused{};
    std::function<void(double, Transform&)> sample;
};

// Keeps resources from one frame alive even if a loader publishes a new
// version while the caller renders models.
struct DrawList {
    std::vector<std::shared_ptr<const Mesh>> leases;
    std::vector<Model3D> models;
    std::vector<PointLight> lights;
};

class Registry {
    struct Row {
        Entity id, parent;
        PersistentId key{};
        Transform local;
        glm::mat4 global{1};
        world::ChunkPos chunk{};
        std::vector<Entity> children;
    };
    struct Storage {
        virtual ~Storage() = default;
        virtual void erase(uint32_t) = 0;
    };
    template<class T> struct Pool final : Storage {
        std::unordered_map<uint32_t, T> data;
        T* find(uint32_t slot) {
            const auto it = data.find(slot);
            return it == data.end() ? nullptr : &it->second;
        }
        void erase(uint32_t slot) override { data.erase(slot); }
    };
    template<class T> Pool<T>* pool(bool create) {
        const std::type_index key(typeid(T));
        const auto it = components_.find(key);
        if (it != components_.end()) return static_cast<Pool<T>*>(it->second.get());
        if (!create) return nullptr;
        auto p = std::make_unique<Pool<T>>();
        auto* result = p.get();
        components_.emplace(key, std::move(p));
        return result;
    }
    std::unordered_map<std::type_index, std::unique_ptr<Storage>> components_;
    std::map<PersistentId, Entity> keys_;
    std::vector<Row> rows_;
    std::vector<uint32_t> free_;
    // Nested queries can rebuild the hierarchy while an outer query is
    // visiting the old order. Only a rebuild needs a writable snapshot.
    std::shared_ptr<std::vector<Entity>> order_ = std::make_shared<std::vector<Entity>>();
    bool reordered_ = false, dirty_ = false;
    const Row& row(Entity) const;
    void unlink(Entity);
    void update();
public:
    Registry() = default;
    Registry(const Registry&) = delete;
    Registry& operator=(const Registry&) = delete;

    Entity create(PersistentId key = 0, Transform local = {}, Entity parent = {});
    bool alive(Entity) const;
    void destroy(Entity); // Destroys attachments too, children first.
    size_t size() const { return rows_.size() - free_.size(); }
    Entity find(PersistentId) const;
    PersistentId persistent(Entity e) const { return row(e).key; }
    Entity parent(Entity e) const { return row(e).parent; }
    void attach(Entity, Entity parent); // Keeps local transform. Empty parent detaches.
    Transform local(Entity e) const { return row(e).local; }
    void set(Entity, Transform);
    glm::mat4 worldMatrix(Entity);
    void shift(glm::vec3 delta);
    // Assign world chunks from the floating origin in render coordinates
    // (+Z south). Attachments always migrate with their root.
    void locate(glm::dvec3 origin);
    world::ChunkPos chunk(Entity e) const { return row(e).chunk; }
    std::vector<Entity> roots(world::ChunkPos) const;

    template<class T, class... Args> T& emplace(Entity e, Args&&... args) {
        static_assert(std::is_same_v<T, std::remove_cvref_t<T>>);
        row(e);
        auto [it, ok] = pool<T>(true)->data.try_emplace(e.slot, std::forward<Args>(args)...);
        if (!ok) throw std::logic_error("Duplicate component");
        return it->second;
    }
    template<class T> T* get(Entity e) {
        static_assert(std::is_same_v<T, std::remove_cvref_t<T>>);
        auto* p = pool<T>(false);
        return p && alive(e) ? p->find(e.slot) : nullptr;
    }
    template<class T> bool remove(Entity e) {
        static_assert(std::is_same_v<T, std::remove_cvref_t<T>>);
        auto* p = pool<T>(false);
        return p && alive(e) && p->data.erase(e.slot) != 0;
    }
    // Parent first. A callback may destroy entities. New entities enter the
    // next query. References to deleted components expire immediately.
    template<class... T, class F> void each(F&& fn) {
        static_assert((std::is_same_v<T, std::remove_cvref_t<T>> && ...));
        // Pools live for the lifetime of the registry. Components can change
        // on every callback, so only cache the pools.
        auto query = [&](Pool<T>*... pools) {
            if (!(... && (pools != nullptr))) return;
            update();
            const auto snapshot = order_;
            for (Entity e : *snapshot) {
                if (!alive(e)) continue;
                auto visit = [&](T*... values) {
                    if ((... && (values != nullptr))) fn(e, *values...);
                };
                visit(pools->find(e.slot)...);
            }
        };
        query(pool<T>(false)...);
    }
    void animate(double dt);
    void gather(DrawList&);
};
} // namespace be::scene
