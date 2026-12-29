#include "Scene/Stage.hpp"
#include "Assets/ModelCache.hpp"
#include "Core/File.hpp"
#include "Renderer/Daylight.hpp"
#include <glm/ext/matrix_transform.hpp>
#include <cmath>
#include <iostream>
#include <stdexcept>
using namespace be::scene;
using namespace glm;
namespace {
void check(bool ok) {
    if (!ok) throw std::runtime_error("Stage assertion failed");
}
bool closeTo(vec3 a, vec3 b) {
    return length(a - b) < .001f;
}
} // namespace
int main() try {
    Orbit rig;
    rig.goal = {{3, 0, -2}, .86f, .75f, 5};
    rig.update(3);
    const auto view = rig.view({50, 25, 1100, 688});
    const vec3 plot{4, 0, -1};
    const auto ray = view.ray(vec2(view.project(plot)));
    check(closeTo(ray.plane(0).value(), plot));
    auto model = translate(mat4(1), plot);
    check(ray.box(model, vec3(.5f)).has_value() && !ray.box(mat4(1), vec3(.1f)));
    check(!Ray{{0, 0, 0}, {1, 0, 0}}.plane(2));
    rig.pan({100, 0}, 688);
    check(length(rig.goal.target - rig.current.target) > 1);
    vec3 route[]{{0, 0, 0}, {1, 0, 0}, {1, 0, 1}, {0, 0, 1}};
    check(closeTo(along(route, -.5f).position, {0, 0, .5f}));
    check(closeTo(along(route, 1.75f).position, {1, 0, .75f}));
    check(closeTo(along(route, 6, false).position, route[3]));
    Particle p{{}, {1, 2, 0}, {0, -4, 0}, 1, 2};
    check(!p.at(0) && !p.at(3) && closeTo(*p.at(2), {1, 0, 0}));
    check(be::daylight(12).day > be::daylight(0).day);
    auto shadow = groundShadow(model, {1, 1, 0}, 0) * vec4(0, 1, 0, 1);
    check(std::abs(shadow.x - 3) < .01f && std::abs(shadow.y) < .01f);
    Stage s;
    be::Mesh a, b;
    auto first = s.add(nullptr, model);
    auto child = s.add(&a, translate(mat4(1), {0, 1, 0}), first);
    s.add(&b);
    s.add(&a, mat4(1), child);
    check(closeTo(vec3(s.world(child)[3]), plot + vec3(0, 1, 0)));
    s.move(first, mat4(1));
    check(closeTo(vec3(s.world(child)[3]), {0, 1, 0}));
    auto grouped = s.models(true);
    check(grouped.size() == 3 && grouped[1].mesh == &a);
    s.add(&a, mat4(1), first, vec3(1), {.45f, .5f, .74f, true});
    check(s.models().back().surface.mapped && s.models().back().surface.emission == .74f);
    s.remove(first);
    check(s.models().size() == 1);
    bool rejected = false;
    try {
        (void)s.world(child);
    } catch (const std::out_of_range&) {
        rejected = true;
    }
    check(rejected);
    constexpr auto bytes = R"({"asset":{"version":"2.0"},"nodes":[{"mesh":0,"translation":[2,0,0]}],
    "meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"}],
    "bufferViews":[{"buffer":0,"byteLength":36}],"buffers":[{"byteLength":36,"uri":"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA"}]})";
    std::string named = bytes;
    named.insert(named.find("\"mesh\":"), "\"name\":\"Door\",");
    named.insert(
        named.find("\"meshes\":"),
        "\"materials\":[{\"pbrMetallicRoughness\":{\"roughnessFactor\":0.2},\"emissiveFactor\":[0.6,0,0]}],");
    named.insert(named.find("\"attributes\":"), "\"material\":0,");
    auto parts = be::decodeModelParts(named);
    const auto& v = parts.at("Door").vertices[1];
    check(closeTo(v.position, {1, 0, 0}) && std::abs(v.uv1.x - .2f) < .001f && std::abs(v.uv1.y - .6f) < .001f);
    bool missing = false;
    try {
        (void)be::decodeModelParts(bytes);
    } catch (const std::runtime_error&) {
        missing = true;
    }
    check(missing);
    auto mesh = be::decodeModel(bytes);
    check(mesh.vertices.size() == 3 && closeTo(mesh.vertices[1].position, {3, 0, 0}) &&
          closeTo(mesh.vertices[0].normal, {0, 0, 1}));
    rejected = false;
    try {
        (void)be::decodeModel("incomplete");
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    check(rejected);
    be::ModelCache cache;
    auto path = std::filesystem::current_path() / "stage-test.gltf";
    be::writeFileReplacing(path, bytes);
    const auto* loaded = &cache.load(path);
    std::filesystem::remove(path);
    check(&cache.load(path) == loaded && cache.size() == 1);
    cache.clear();
    check(!cache.size());
    std::cout << "Stage, camera, picking, paths, daylight and embedded model cache passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
