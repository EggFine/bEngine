#include "Assets/TextureCook.hpp"
#include "Core/Log.hpp"
#include "Platform/Window.hpp"
#include "Renderer/Renderer.hpp"
#include "RHI/Vulkan/Textures.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <stdexcept>
#include <string_view>
#include <thread>

using namespace be;
namespace fs = std::filesystem;

namespace {
int failures = 0;
void check(bool ok, const char* name, double value = 0) {
    std::printf("%s  %s (%.4f)\n", ok ? "PASS" : "FAIL", name, value);
    failures += !ok;
}

Texture image(uint32_t w, uint32_t h, bool srgb, auto&& pixel) {
    Texture t;
    t.width = w;
    t.height = h;
    t.srgb = srgb;
    t.rgba.resize(size_t(w) * h * 4);
    for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < w; ++x) {
            const glm::u8vec4 c = pixel(x, y);
            for (int k = 0; k < 4; ++k) t.rgba[(size_t(y) * w + x) * 4 + size_t(k)] = c[k];
        }
    return t;
}

double psnr(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, int channels = 4) {
    double e = 0;
    size_t n = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        if (int(i % 4) >= channels) continue;
        const double d = double(a[i]) - double(b[i]);
        e += d * d;
        ++n;
    }
    return e <= 0 ? 99 : 10 * std::log10(255.0 * 255.0 / (e / double(n)));
}

// Images with the content real textures have: smooth light, hard edges between
// materials, fine noise, and foliage cut-outs.
Texture gradient() {
    return image(256, 256, true, [](uint32_t x, uint32_t y) {
        return glm::u8vec4(x, y, uint8_t((x + y) / 2), 255);
    });
}
Texture edges() {
    return image(256, 256, true, [](uint32_t x, uint32_t y) {
        const bool a = (x / 7 + y / 11) % 2, b = (x * 3 + y * 5) % 37 < 18;
        return a ? glm::u8vec4(200, 60, 40, 255) : b ? glm::u8vec4(30, 90, 180, 255) : glm::u8vec4(230, 220, 190, 255);
    });
}
Texture noise() {
    std::mt19937 random(7);
    return image(256, 256, true, [&](uint32_t x, uint32_t y) {
        const int base = 100 + int(60 * std::sin(x * .05) * std::cos(y * .07));
        const auto n = [&] { return uint8_t(std::clamp(base + int(random() % 41) - 20, 0, 255)); };
        return glm::u8vec4(n(), n(), n(), 255);
    });
}
Texture leaves() {
    return image(256, 256, true, [](uint32_t x, uint32_t y) {
        const float u = x / 32.f, v = y / 32.f;
        const float d = std::hypot(std::fmod(u, 1.f) - .5f, std::fmod(v, 1.f) - .5f);
        const uint8_t alpha = d < .35f ? 255 : d < .4f ? uint8_t(255 * (.4f - d) / .05f) : 0;
        return glm::u8vec4(uint8_t(40 + x % 60), uint8_t(110 + y % 80), 30, alpha);
    });
}
Texture bumps() {
    return image(256, 256, false, [](uint32_t x, uint32_t y) {
        const float nx = .5f * std::sin(x * .1f), ny = .5f * std::cos(y * .13f);
        const float nz = std::sqrt(std::max(0.f, 1 - nx * nx - ny * ny));
        return glm::u8vec4(uint8_t((nx + 1) * 127.5f), uint8_t((ny + 1) * 127.5f), uint8_t((nz + 1) * 127.5f), 255);
    });
}

void testCodec() {
    struct Case { const char* name; Texture t; TextureUse use; double floor; };
    Case cases[]{
        {"gradient keeps 44 dB", gradient(), TextureUse::Color, 44},
        // Three colours meeting in one 4x4 block need BC7's three-subset modes,
        // which bEngine does not write yet. Two-colour edges are near exact.
        {"material edges keep 35 dB", edges(), TextureUse::Color, 35},
        {"fine noise keeps 32 dB", noise(), TextureUse::Color, 32},
        {"alpha cut-outs keep 36 dB", leaves(), TextureUse::Color, 36},
        {"normal map keeps 40 dB in X and Y", bumps(), TextureUse::Normal, 40},
    };
    double pixels = 0, seconds = 0;
    for (auto& c : cases) {
        const auto source = c.t.rgba;
        const auto start = std::chrono::steady_clock::now();
        const float reported = cookTexture(c.t, c.use);
        seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        pixels += double(c.t.width) * c.t.height;
        const auto pixels0 = texturePixels(c.t);
        const double measured = psnr(source, pixels0, c.use == TextureUse::Normal ? 2 : 4);
        c.t.name = c.name;
        c.t.nearest = true;
        c.t.u = Wrap::Clamp;
        c.t.v = Wrap::Mirror;
        const auto fallback = vulkan::decoded(c.t);
        check(fallback.format == TextureFormat::RGBA8 && fallback.levels.empty() &&
              fallback.width == c.t.width && fallback.height == c.t.height &&
              fallback.u == c.t.u && fallback.v == c.t.v && fallback.nearest &&
              fallback.name == c.name && fallback.srgb == c.t.srgb, "Fallback sampling and size");
        auto expected = pixels0;
        if (c.use == TextureUse::Normal) {
            for (size_t i = 0; i < expected.size(); i += 4) {
                const float x = expected[i] / 127.5f - 1, y = expected[i + 1] / 127.5f - 1;
                expected[i + 2] = uint8_t(std::lround((std::sqrt(std::max(0.f, 1 - x*x - y*y)) + 1) * 127.5f));
            }
        }
        check(fallback.rgba == expected, "Software texture fallback pixels");
        check(measured >= c.floor, c.name, measured);
        check(std::abs(measured - reported) < .05, "reported PSNR matches decoding", reported);
    }
    (void)pixels; (void)seconds;
    // Speed on a texture of a realistic size with mixed content.
    auto large = image(1024, 1024, true, [](uint32_t x, uint32_t y) {
        const int n = int((x * 2654435761u ^ y * 40503u) >> 27);
        const bool edge = (x / 37 + y / 53) % 2;
        return glm::u8vec4(uint8_t((edge ? 160 : 60) + n), uint8_t(90 + (x + y) / 16 + n), uint8_t(40 + y / 8), 255);
    });
    const auto start = std::chrono::steady_clock::now();
    cookTexture(large, TextureUse::Color);
    const double rate = 1024.0 * 1024 * 4 / 3 / std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() / 1e6;
    std::printf("INFO  encoder speed %.1f megapixels per second, mipmaps included\n", rate);

    // Every pixel of a solid block survives exactly.
    Block solid{};
    for (size_t i = 0; i < 64; i += 4) { solid[i] = 17; solid[i + 1] = 201; solid[i + 2] = 99; solid[i + 3] = 255; }
    check(decodeBlock(TextureFormat::BC7, encodeBc7(solid)) == solid, "solid colour block is exact");
    // Each BC7 endpoint shares one p-bit across RGBA, so clear alpha over odd
    // colour values can be off by one level, never more.
    Block clear = solid;
    for (size_t i = 3; i < 64; i += 4) clear[i] = 0;
    const auto back = decodeBlock(TextureFormat::BC7, encodeBc7(clear));
    int off = 0;
    for (size_t i = 0; i < 64; ++i) off = std::max(off, std::abs(int(back[i]) - int(clear[i])));
    check(off <= 1, "transparent block within one level", off);

    // Mipmaps of an sRGB checkerboard average light, not encoded values.
    auto board = image(8, 8, true, [](uint32_t x, uint32_t y) {
        return (x + y) % 2 ? glm::u8vec4(255, 255, 255, 255) : glm::u8vec4(0, 0, 0, 255);
    });
    cookTexture(board, TextureUse::Color);
    check(board.levels.size() == 4, "full mip chain", double(board.levels.size()));
    const auto grey = texturePixels(board, 1);
    check(std::abs(int(grey[0]) - 188) <= 2, "sRGB mip averages in linear light", grey[0]);
    auto flat = image(8, 8, false, [](uint32_t x, uint32_t) {
        return x % 2 ? glm::u8vec4(218, 128, 218, 255) : glm::u8vec4(38, 128, 218, 255);
    });
    cookTexture(flat, TextureUse::Normal);
    const auto down = texturePixels(flat, 1);
    const double nx = down[0] / 127.5 - 1;
    check(std::abs(nx) < .03, "normal mip averages directions", nx);

    // Odd sizes are padded to whole blocks and decode to their own size.
    auto odd = image(13, 7, true, [](uint32_t x, uint32_t y) { return glm::u8vec4(x * 19, x * 11 + y, 80, 255); });
    const auto oddSource = odd.rgba;
    cookTexture(odd, TextureUse::Color);
    check(psnr(oddSource, texturePixels(odd)) > 40, "odd-sized texture", psnr(oddSource, texturePixels(odd)));
    bool same = true;
    for (uint32_t y = 0; y < 7; ++y)
        for (uint32_t x = 0; x < 13; ++x) {
            const auto p = texel(odd, x, y);
            const auto all = texturePixels(odd);
            for (int k = 0; k < 4; ++k) same &= p[k] == all[(size_t(y) * 13 + x) * 4 + size_t(k)];
        }
    check(same, "texel matches the decoded level");
}

void testCache() {
    const auto dir = fs::temp_directory_path() / "bengine-texture-cache-test";
    fs::remove_all(dir);
    setTextureCache(dir);
    auto t = edges();
    cookTexture(t, TextureUse::Color);
    const uint64_t key = hashBytes(std::span<const uint8_t>(t.levels[0].data(), 64), 3);
    check(key != hashBytes(std::span<const uint8_t>(t.levels[0].data(), 64), 4), "seed changes the key");
    check(!loadCooked(key), "empty cache misses");
    storeCooked(key, t);
    const auto back = loadCooked(key);
    check(back && back->levels == t.levels && back->format == t.format && back->width == t.width && back->srgb,
          "cooked texture round-trips through the cache");
    // A truncated entry is a miss, not a crash.
    for (const auto& e : fs::directory_iterator(dir)) fs::resize_file(e.path(), fs::file_size(e.path()) / 2);
    check(!loadCooked(key), "truncated entry misses");
    setTextureCache({});
    fs::remove_all(dir);
}

// Textures leave memory once uploaded and come back from the cache.
void testRelease() {
    const auto dir = fs::temp_directory_path() / "bengine-texture-release-test";
    fs::remove_all(dir);
    setTextureCache(dir);
    // Two textures of one size with other pixels, and the first once more.
    Mesh mesh;
    const auto add = [&](Texture t, uint64_t key, const char* name) {
        cookTexture(t, TextureUse::Color);
        t.name = name;
        if (storeCooked(key, t)) t.cooked = key;
        mesh.textures.push_back(std::move(t));
    };
    add(edges(), 101, "edges");
    add(gradient(), 102, "gradient");
    add(edges(), 101, "edges");
    const auto whole = mesh;
    const auto same = [&] {
        bool all = mesh.textures.size() == whole.textures.size();
        for (size_t i = 0; all && i < whole.textures.size(); ++i) all = mesh.textures[i].levels == whole.textures[i].levels;
        return all;
    };
    size_t bytes = 0;
    for (const auto& t : whole.textures) bytes += textureBytes(t);
    check(releaseTextures(mesh) == bytes, "release frees every byte", double(bytes));
    bool gone = true;
    for (const auto& t : mesh.textures) gone &= t.released() && t.levels.capacity() == 0;
    check(gone, "released textures hold no pixels");
    check(!sameTexture(mesh.textures[0], mesh.textures[1]), "released textures of one size stay apart");
    check(sameTexture(mesh.textures[0], mesh.textures[2]), "one released texture equals itself");
    check(sameTexture(mesh.textures[0], whole.textures[0]) && !sameTexture(mesh.textures[1], whole.textures[0]),
          "a released texture compares with one in memory");
    const auto refused = [](auto&& read) {
        try { read(); } catch (const std::logic_error&) { return true; }
        return false;
    };
    check(refused([&] { (void)texel(mesh.textures[0], 0, 0); }) && refused([&] { (void)texturePixels(mesh.textures[0]); }),
          "reading a released texture is refused");
    restoreTextures(mesh);
    check(same(), "restored textures are the same byte for byte");
    // Several threads at once, each with a mesh of its own.
    std::vector<Mesh> meshes(8, whole);
    std::vector<uint8_t> right(meshes.size());
    {
        std::vector<std::jthread> threads;
        for (size_t i = 0; i < meshes.size(); ++i) threads.emplace_back([&, i] {
            bool all = true;
            for (int round = 0; round < 10; ++round) {
                all &= releaseTextures(meshes[i]) == bytes;
                restoreTextures(meshes[i]);
                for (size_t k = 0; k < whole.textures.size(); ++k) all &= meshes[i].textures[k].levels == whole.textures[k].levels;
            }
            right[i] = all;
        });
    }
    check(std::ranges::all_of(right, [](uint8_t r) { return r != 0; }), "several threads release and restore at once");
    // A lost entry is named, and nothing else changes.
    releaseTextures(mesh);
    const auto lost = dir / "0000000000000066.btex", aside = dir / "aside"; // Key 102.
    fs::rename(lost, aside);
    std::string message;
    try { restoreTextures(mesh); } catch (const std::runtime_error& e) { message = e.what(); }
    check(message.contains("gradient") && !message.contains("edges"), "a lost entry is named");
    check(mesh.textures[0].released() && mesh.textures[1].released(), "a failed restore changes nothing");
    fs::rename(aside, lost);
    restoreTextures(mesh);
    check(same(), "an entry that is back restores");
    // Nothing leaves memory that the cache could not give back.
    fs::resize_file(lost, fs::file_size(lost) / 2);
    check(releaseTexture(mesh.textures[1]) == 0 && !mesh.textures[1].levels.empty(), "a truncated entry keeps the pixels");
    for (const auto& name : {"0000000000000065.btex", "0000000000000066.btex"}) fs::remove(dir / name);
    check(releaseTextures(mesh) == 0 && same(), "missing entries keep the pixels");
    auto plain = edges();
    plain.cooked = 101;
    check(releaseTexture(plain) == 0 && !plain.rgba.empty(), "RGBA8 textures keep their pixels");
    setTextureCache({});
    check(!storeCooked(101, whole.textures[0]), "without a cache nothing is stored");
    check(releaseTextures(mesh) == 0 && same(), "without a cache nothing is released");
    // A file has the directory's name, so writing fails and says so.
    fs::remove_all(dir);
    std::ofstream(dir) << "taken";
    setTextureCache(dir);
    check(!storeCooked(101, whole.textures[0]), "a failed write is reported");
    setTextureCache({});
    fs::remove_all(dir);
}

// The hardware decoder is the reference: every partition, rotation and mode
// the encoder writes, and BC5, must decode the same on the GPU.
int gpuCheck(const fs::path& bin) {
    VideoSystem video;
    auto log = makeLogger(bin / "texture-qa.log");
    ValidationLog validation;
    Window window("Texture validation", Extent{320, 180}, WindowApi::Vulkan);
    Mesh mesh;
    mesh.vertices = {{{0, 0, 0}}, {{1, 0, 0}}, {{0, 1, 0}}};
    mesh.indices = {0, 1, 2};
    mesh.parts = {{0, 3}};
    RendererOptions options{bin / "Shaders", {}, "", true};
    Renderer renderer(window, *log, validation, options, mesh);
    std::mt19937 random(11);
    std::vector<uint8_t> bc7, bc5;
    std::vector<Block> sources;
    // 64 partitions in modes 1 and 3, four rotations in mode 5, mode 6, then free choice.
    std::vector<Bc7Choice> choices;
    for (int p = 0; p < 64; ++p) choices.push_back({1, p, -1});
    for (int p = 0; p < 64; ++p) choices.push_back({3, p, -1});
    for (int r = 0; r < 4; ++r) choices.push_back({5, -1, r});
    choices.push_back({6, -1, -1});
    while (choices.size() < 256) choices.push_back({});
    for (const auto& choice : choices) {
        Block b{};
        for (auto& v : b) v = uint8_t(random());
        if (choice.mode == 1 || choice.mode == 3 || (choice.mode < 0 && random() % 2))
            for (size_t i = 3; i < 64; i += 4) b[i] = 255;
        sources.push_back(b);
        const auto e = encodeBc7(b, choice);
        bc7.insert(bc7.end(), e.begin(), e.end());
        const auto n = encodeBc5(b);
        bc5.insert(bc5.end(), n.begin(), n.end());
    }
    // Blocks laid out as a 64x16 texture: block k at column k%16, row k/16.
    const uint32_t width = 64, height = 64;
    double mean = 0;
    const auto compare = [&](TextureFormat format, const std::vector<uint8_t>& blocks, int tolerance) {
        const auto gpu = renderer.decodeOnGpu(format, width, height, blocks);
        int worst = 0, wrongBlocks = 0, firstWrong = -1;
        double sum = 0;
        for (size_t k = 0; k < blocks.size() / 16; ++k) {
            const auto cpu = decodeBlock(format, std::span<const uint8_t, 16>(&blocks[k * 16], 16));
            const size_t bx = k % 16, by = k / 16;
            int blockWorst = 0;
            for (size_t y = 0; y < 4; ++y)
                for (size_t x = 0; x < 4; ++x)
                    for (size_t c = 0; c < 4; ++c) {
                        const int g = gpu[((by * 4 + y) * width + bx * 4 + x) * 4 + c];
                        const int d = std::abs(g - int(cpu[(y * 4 + x) * 4 + c]));
                        blockWorst = std::max(blockWorst, d);
                        sum += d;
                    }
            worst = std::max(worst, blockWorst);
            if (blockWorst > tolerance) {
                ++wrongBlocks;
                if (firstWrong < 0) firstWrong = int(k);
            }
        }
        if (firstWrong >= 0) std::printf("INFO  first mismatching block %d\n", firstWrong);
        mean = sum / double(gpu.size() / (format == TextureFormat::BC5 ? 2 : 1)); // BC5 carries red and green only.
        return std::pair{wrongBlocks, worst};
    };
    const auto [bad7, worst7] = compare(TextureFormat::BC7, bc7, 0);
    check(bad7 == 0, "GPU decodes every BC7 block bit-exactly", worst7);
    // BC4 interpolation is not exact in hardware: this GPU uses weights near
    // 7/16 where the format's ideal is 3/7. The layout must still match.
    const auto [bad5, worst5] = compare(TextureFormat::BC5, bc5, 8);
    check(bad5 == 0, "GPU decodes BC5 within eight levels", worst5);
    check(mean < 1.5, "GPU BC5 red and green average within one and a half levels", mean);
    check(validation.errors == 0, "no validation errors", validation.errors);
    std::printf(failures ? "Texture GPU tests failed\n" : "Texture GPU tests passed\n");
    return failures ? 1 : 0;
}
} // namespace

int main(int argc, char** argv) {
    if (argc >= 2 && std::string_view(argv[1]) == "--gpu") return gpuCheck(fs::absolute(argv[0]).parent_path());
    testCodec();
    testCache();
    testRelease();
    std::printf(failures ? "Texture tests failed\n" : "Texture tests passed\n");
    return failures ? 1 : 0;
}
