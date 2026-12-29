#include "Assets/Pack.hpp"
#include "Assets/Gltf.hpp"
#include "Assets/SceneAssets.hpp"
#include "Assets/TextureCook.hpp"
#include "Core/File.hpp"
#include <array>
#include <chrono>
#include <iostream>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace be;
namespace {
struct Folder {
    fs::path path = fs::current_path() / ("scene-asset-check-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ~Folder() { std::error_code ignored; fs::remove_all(path, ignored); }
};
}
int main() try {
    Folder tmp;
    const auto input = tmp.path / "source", loose = tmp.path / "loose", file = tmp.path / "content.pack";
    fs::create_directories(input / "model");
    fs::create_directories(loose / "model");
    std::array<float, 9> xyz{0,0,0, 1,0,0, 0,1,0};
    const auto points = [&] { return std::string(reinterpret_cast<const char*>(xyz.data()), sizeof(xyz)); };
    writeFileReplacing(input / "model/points 1.bin", points());
    writeFileReplacing(input / "model/item.gltf", R"({
        "asset":{"version":"2.0"},
        "buffers":[{"uri":"points%201.bin","byteLength":36}],
        "bufferViews":[{"buffer":0,"byteLength":36,"byteStride":12}],
        "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]}],
        "images":[{"uri":"../image.png"}],"textures":[{"source":0}],
        "materials":[{"pbrMetallicRoughness":{"baseColorTexture":{"index":0}}}],
        "meshes":[{"primitives":[{"attributes":{"POSITION":0},"material":0}]}],
        "nodes":[{"mesh":0}],"scenes":[{"nodes":[0]}],"scene":0
    })");
    fs::copy_file(fs::path(TEST_ART), input / "image.png");
    assets::packDirectory(input, file);
    setTextureCache(tmp.path / "textures");
    AssetManager manager({.root = loose, .pack = file});
    assets::registerScenes(manager);
    auto model = manager.loadAsync<StaticScene>("model/item.gltf");
    auto image = manager.loadAsync<Texture>("image.png");
    manager.wait();
    if (!model.ready() || model.snapshot()->mesh.maximum.x != 1) throw std::runtime_error("Packed glTF: " + model.error());
    if (!image.ready() || image.snapshot()->rgba.empty()) throw std::runtime_error("Packed PNG: " + image.error());
    if (model.snapshot()->mesh.textures.empty() || !model.snapshot()->mesh.textures.front().cooked ||
        cookStats().cooked != 1) throw std::runtime_error("External glTF image was not cooked");
    xyz[3] = 2;
    writeFileReplacing(loose / "model/points 1.bin", points());
    if (manager.poll() != 1) throw std::runtime_error("Missing external dependency");
    manager.wait();
    if (model.version() != 2 || model.snapshot()->mesh.maximum.x != 2 || image.version() != 1)
        throw std::runtime_error("External glTF buffer was not refreshed");
    if (cookStats().cached != 1 || cookStats().cooked != 1) throw std::runtime_error("Texture cache missed");
    const auto png = readFile(input / "image.png", 16u << 20);
    writeFileReplacing(loose / "embedded.bin", points() + png);
    auto embedded = readFile(input / "model/item.gltf", 4096);
    auto replace = [&](std::string_view key, std::string value) {
        embedded.replace(embedded.find(key), key.size(), value);
    };
    replace(R"("points%201.bin","byteLength":36)", R"("embedded.bin","byteLength":)" + std::to_string(36 + png.size()));
    replace(R"("byteStride":12})", R"("byteStride":12},{"buffer":0,"byteOffset":36,"byteLength":)" + std::to_string(png.size()) + "}");
    replace(R"("uri":"../image.png")", R"("bufferView":1,"mimeType":"image/png")");
    writeFileReplacing(loose / "embedded.gltf", embedded);
    const auto scene = loadGltf(loose / "embedded.gltf");
    if (scene.mesh.textures.size() != 1 || scene.mesh.textures.front().cooked != model.snapshot()->mesh.textures.front().cooked)
        throw std::runtime_error("Embedded glTF texture differs from packed image");
    writeFileReplacing(loose / "empty.gltf", "");
    bool rejected = false;
    try { (void)loadGltf(loose / "empty.gltf"); } catch (const std::runtime_error&) { rejected = true; }
    if (!rejected) throw std::runtime_error("Empty glTF accepted");
    std::cout << "Packed textures, external glTF buffers and hot reload passed\n";
    return 0;
} catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
