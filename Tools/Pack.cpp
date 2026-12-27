#include "Assets/Pack.hpp"
#include "Audio/Clip.hpp"
#include "Core/File.hpp"
#ifdef BENGINE_PACK_SCENES
#include "Assets/SceneAssets.hpp"
#include "Assets/TextureCook.hpp"
#endif
#include <algorithm>
#include <cctype>
#include <iostream>
#include <stdexcept>

namespace {
// Predecode effects to PCM16 WAV. Keep the logical path: decodeClip reads
// the header, so loose originals and cooked entries use the same loader.
be::assets::PackedFile pcm(be::assets::PackedFile f) {
    const auto clip = be::audio::decodeClip(std::as_bytes(std::span(f.bytes)));
    if (clip.samples.size() > (UINT32_MAX - 36) / 2) throw std::length_error("PCM file too large");
    const auto size = uint32_t(clip.samples.size() * 2);
    auto& out = f.bytes;
    out = "RIFF";
    const auto put = [&](uint32_t n, unsigned count = 4) {
        for (unsigned i = 0; i < count; ++i) out.push_back(char(n >> (8 * i)));
    };
    put(size + 36);
    out += "WAVEfmt ";
    put(16);
    put(1, 2);
    put(clip.channels, 2);
    put(clip.rate);
    put(clip.rate * clip.channels * 2);
    put(clip.channels * 2, 2);
    put(16, 2);
    out += "data";
    put(size);
    out.reserve(size_t(size) + 44);
    for (auto sample : clip.samples) put(uint16_t(sample), 2);
    return f;
}
} // namespace

int main(int argc, char** argv) try {
    namespace fs = std::filesystem;
    constexpr auto usage = "Usage: bEnginePack DIRECTORY OUTPUT [--pcm]"
#ifdef BENGINE_PACK_SCENES
        " [--texture-cache DIRECTORY]"
#endif
        ;
    if (argc < 3) throw std::invalid_argument(usage);
    const auto root = fs::canonical(be::fromUtf8(argv[1]));
    const auto file = be::fromUtf8(argv[2]);
    bool audio = false;
#ifdef BENGINE_PACK_SCENES
    std::unique_ptr<be::AssetManager> scenes;
#endif
    for (int i = 3; i < argc; ++i) {
        const std::string_view flag = argv[i];
        if (flag == "--pcm" && !audio) { audio = true; continue; }
#ifdef BENGINE_PACK_SCENES
        if (flag == "--texture-cache" && !scenes && i + 1 < argc) {
            const auto cache = fs::weakly_canonical(fs::absolute(be::fromUtf8(argv[++i])));
            const auto relative = cache.lexically_relative(root);
            if (!relative.empty() && *relative.begin() != "..")
                throw std::invalid_argument("Use a texture cache outside the input directory");
            fs::create_directories(cache);
            be::setTextureCache(cache);
            scenes = std::make_unique<be::AssetManager>(be::AssetOptions{.root = root, .pack = {}, .budget = 0, .workers = 1});
            be::assets::registerScenes(*scenes);
            continue;
        }
#endif
        throw std::invalid_argument(usage);
    }
    be::assets::packDirectory(root, file, [&](be::assets::PackedFile f) {
        auto ext = be::pathText(be::fromUtf8(f.name).extension());
        std::ranges::transform(ext, ext.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
        if (audio && (ext == ".wav" || ext == ".ogg")) return pcm(std::move(f));
#ifdef BENGINE_PACK_SCENES
        if (scenes && (ext == ".gltf" || ext == ".glb")) {
            const auto handle = scenes->loadAsync<be::StaticScene>(f.name);
            scenes->wait();
            const auto scene = handle.snapshot();
            if (!scene) throw std::runtime_error(f.name + ": " + handle.error());
            for (const auto& texture : scene->mesh.textures)
                if (!texture.cooked) throw std::runtime_error("Cannot cache a texture for " + f.name);
        }
#endif
        return f;
    });
#ifdef BENGINE_PACK_SCENES
    if (scenes) {
        const auto stats = be::cookStats();
        std::cout << stats.cooked << " textures cooked, " << stats.cached << " reused\n";
    }
#endif
    std::cout << be::assets::Pack(file).size() << " assets packed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
