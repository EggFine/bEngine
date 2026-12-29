#include "Assets/AudioAssets.hpp"
#include "Assets/ModelAssets.hpp"
#include "Core/File.hpp"
#include "Scene/EntityAudio.hpp"
#ifdef BE_TEST_PHYSICS
#include "Scene/EntityPhysics.hpp"
#endif
#include <iostream>

using namespace be;
using namespace be::scene;
namespace {
void check(bool ok, const char* error) {
    if (!ok) throw std::runtime_error(error);
}
struct Item { int value; };

void nestedQueries() {
    Registry r;
    auto first = r.create(), second = r.create(), last = r.create();
    for (auto e : {first, second, last}) r.emplace<Item>(e, 1);
    std::vector<Entity> outer, inner;
    Entity replacement;
    r.each<Item>([&](Entity e, Item&) {
        outer.push_back(e);
        if (e != first) return;
        r.destroy(second);
        replacement = r.create();
        r.emplace<Item>(replacement, 2);
        r.attach(first, last);
        r.worldMatrix(first);
        r.each<Item>([&](Entity other, Item&) { inner.push_back(other); });
        r.remove<Item>(last);
    });
    check(replacement.slot == second.slot && outer == std::vector{first}, "Stale slot in outer query");
    check(inner == std::vector{replacement, last, first}, "Nested hierarchy order");
    try {
        r.each<>([&](Entity e) { r.destroy(e); throw std::runtime_error("stop"); });
    } catch (const std::runtime_error&) {}
    outer.clear();
    r.each<>([&](Entity e) { outer.push_back(e); });
    check(outer == std::vector{last, first}, "Query cleanup after exception");
}
}
int main() try {
    nestedQueries();
    Registry scene;
    auto root = scene.create(45, {{2, 0, 1}});
    auto child = scene.create(96, {{1, 2, 3}}, root);
    auto lamp = scene.create(0, {{0, 1, 0}}, child);
    scene.emplace<Light>(lamp);
    scene.emplace<Item>(lamp, 4);
    scene.emplace<Item>(root, 5);
    scene.emplace<Animator>(child).sample = [](double t, Transform& tr) { tr.position.x += float(t); };
    scene.animate(.5);
    check(glm::vec3(scene.worldMatrix(lamp)[3]) == glm::vec3(3.5f, 3, 4), "Animation hierarchy");
    bool bad = false;
    try { scene.attach(root, lamp); } catch (const std::invalid_argument&) { bad = true; }
    check(bad, "Cycle allowed");
    bad = false;
    try { scene.create(45); } catch (const std::invalid_argument&) { bad = true; }
    check(bad && scene.size() == 3, "Duplicate save identity");
    scene.locate({-3, 0, 0});
    check(scene.chunk(lamp) == world::ChunkPos{-1, -1}, "Follow parent chunk");
    scene.shift({-64, 0, 64});
    scene.locate({61, 0, -64});
    check(scene.roots({-1, -1}) == std::vector{root} && scene.find(96) == child, "Rebase");
    int sum = 0;
    scene.each<Item, Light>([&](Entity, Item& item, Light&) { sum += item.value; });
    check(sum == 4 && scene.remove<Item>(lamp) && !scene.remove<Item>(lamp), "Component filter");
    scene.attach(lamp, {});
    scene.destroy(child);
    auto replacement = scene.create(96);
    check(!scene.alive(child) && scene.find(96) == replacement && scene.alive(lamp), "Stale handle alias");
    scene.attach(lamp, replacement);
    scene.destroy(replacement);
    check(!scene.alive(lamp) && scene.size() == 1, "Subtree cleanup");

    AssetManager manager;
    assets::registerModels(manager);
    auto path = std::filesystem::current_path() / "entity-mesh.gltf";
    writeFileReplacing(path, R"({"asset":{"version":"2.0"},"nodes":[{"mesh":0}],
    "meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"}],
    "bufferViews":[{"buffer":0,"byteLength":36}],"buffers":[{"byteLength":36,"uri":"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA"}]})");
    scene.emplace<MeshRenderer>(root).mesh = manager.loadAsync<Mesh>("entity-mesh.gltf");
    scene.emplace<Light>(root);
    manager.loader<audio::Clip>([](const AssetSource&) {
        return Decoded<audio::Clip>{{std::vector<int16_t>(500, 300)}, 1000};
    });
    scene.emplace<AudioSource>(root).clip = manager.loadAsync<audio::Clip>("demo");
    manager.wait();
    std::filesystem::remove(path);
    audio::Mixer mixer;
    SoundStage sound(mixer);
    sound.update(scene);
    DrawList list;
    scene.gather(list);
    check(list.lights.size() == 1 && list.models.size() == 1 && sound.size() == 1, "Scene outputs");
#ifdef BE_TEST_PHYSICS
    auto world = std::make_shared<physics::World>();
    physics::Body body;
    body.shape = physics::Shape::box(glm::vec3(.25f));
    auto falling = scene.create(824, {{1, 4, 0}});
    auto id = bindBody(scene, falling, world, body).id();
    body.motion = physics::Motion::Driven;
    auto driven = bindBody(scene, root, world, body).id();
    scene.set(root, {{3, 3, 2}});
    for (int n = 0; n < 5; ++n) simulate(scene, *world, 1./60);
    check(scene.local(falling).position.y < 4 && glm::distance(world->get(driven).position, glm::vec3(3,3,2)) < .001f,
          "Two-way physics synchronization");
    scene.destroy(falling);
    check(!world->contains(id), "Orphan body");
#endif
    scene.each<Item>([&](Entity e, Item&) { scene.destroy(e); });
    sound.update(scene);
    manager.trim(0);
    check(scene.size() == 0 && !sound.size() && list.models[0].mesh->vertices.size() == 3, "Frame lease");
    std::cout << "Entities, attachments, queries, resources and synchronization passed\n";
    return 0;
} catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
