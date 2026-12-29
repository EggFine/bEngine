#include "Assets/AssetManager.hpp"
#include "Assets/AudioAssets.hpp"
#include "Assets/Pack.hpp"
#include "Core/File.hpp"
#include <array>
#include <chrono>
#include <iostream>
#include <future>
#include <stdexcept>
#include <thread>

using namespace be;
namespace fs = std::filesystem;
namespace {
void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
struct Folder {
    fs::path path = fs::current_path() / ("asset-check-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ~Folder() { std::error_code ec; fs::remove_all(path, ec); }
};
struct Recipe { std::string text; };
}
int main() try {
    Folder tmp;
    const auto root = tmp.path / "source", output = tmp.path / "assets.bin";
    fs::create_directories(root / "models");
    writeFileReplacing(root / "common", "blue");
    writeFileReplacing(root / "models/first", "../common");
    writeFileReplacing(root / "binary", std::string("a\0b", 3));
    assets::packDirectory(root, output);
    const auto original = readFile(output, 10000);
    assets::packDirectory(root, output);
    check(original == readFile(output, 10000), "Pack order varies");
    check(assets::Pack(output).read("binary", 3) == std::string("a\0b", 3), "Packed zero byte");
    writeFileReplacing(tmp.path / "bad", original.substr(0, original.size() - 1));
    bool rejected = false;
    try { (void)assets::Pack(tmp.path / "bad"); } catch (const std::exception&) { rejected = true; }
    check(rejected, "Truncated pack");
    const auto loose = tmp.path / "loose";
    fs::create_directories(loose);
    AssetHandle<Recipe> kept;
    std::atomic<int> decoded{};
    {
        AssetManager manager({.root = loose, .pack = output});
        manager.loader<Recipe>([&](const AssetSource& src) {
            ++decoded;
            const auto dependency = src.read();
            auto extra = std::async(std::launch::async, [&] { return src.read(dependency); });
            const auto data = src.read(dependency);
            check(data == extra.get(), "Parallel reads disagreed");
            if (data == "broken") throw std::runtime_error("bad input");
            return Decoded<Recipe>{{data}, data.size()};
        });
        assets::registerAudio(manager);
        std::array<AssetHandle<Recipe>, 16> refs;
        {
            std::vector<std::jthread> calls;
            for (auto& h : refs) calls.emplace_back([&manager, &h] { h = manager.loadAsync<Recipe>("models/./first"); });
        }
        kept = manager.loadAsync<Recipe>("models/first");
        auto raw = manager.loadAsync<std::string>("models/first");
        auto invalid = manager.loadAsync<audio::Clip>("binary");
        manager.wait();
        for (const auto& h : refs) check(h == kept, "Request duplicated");
        check(decoded == 1 && kept.snapshot()->text == "blue" && *raw.snapshot() == "../common", "Typed decode");
        check(!invalid.ready() && !invalid.loading() && !invalid.error().empty(), "Decoder failure");
        auto before = kept.snapshot();
        writeFileReplacing(loose / "common", "green");
        check(manager.poll() == 1, "Override not detected");
        manager.wait();
        check(kept.version() == 2 && before->text == "blue" && kept.snapshot()->text == "green", "Snapshot lifetime");
        writeFileReplacing(loose / "common", "broken");
        manager.poll();
        manager.wait();
        check(kept.version() == 2 && kept.snapshot()->text == "green" && kept.error() == "bad input", "Failed reload");
        fs::remove(loose / "common");
        manager.poll();
        manager.wait();
        check(kept.version() == 3 && kept.snapshot()->text == "blue" && kept.error().empty(), "Pack fallback");
        fs::create_directories(loose / "models");
        writeFileReplacing(loose / "models/first", "../missing");
        writeFileReplacing(loose / "common", "edited");
        manager.poll();
        manager.wait();
        check(!kept.error().empty() && manager.poll() == 0, "Failed reload kept repeating");
        writeFileReplacing(loose / "missing", "blue");
        check(manager.poll() == 1, "Missing dependency was not watched");
        manager.wait();
        check(kept.version() == 4 && kept.error().empty(), "Reload after repair");
        rejected = false;
        try { (void)manager.loadAsync<int>("unused"); } catch (const std::invalid_argument&) { rejected = true; }
        check(rejected, "Absent loader");
        rejected = false;
        try { (void)manager.loadAsync<std::string>("../bad"); } catch (const std::invalid_argument&) { rejected = true; }
        check(rejected, "Directory escape");
        auto bytes = raw.snapshot();
        raw = {};
        invalid = {};
        manager.trim(0);
        check(manager.stats().pinned == 2 && manager.stats().entries == 2, "Snapshot not pinned");
        bytes.reset();
        manager.poll();
        check(manager.stats().entries == 1 && manager.stats().bytes == 4, "Budget");
    }
    check(kept.snapshot()->text == "blue", "Manager destroyed live snapshot");
    {
        AssetManager manager({.root = root, .pack = {}});
        auto a = manager.loadAsync<std::string>("common");
        auto b = manager.loadAsync<std::string>("binary");
        manager.wait();
        auto old = a.snapshot();
        std::weak_ptr<const std::string> cold = b.snapshot();
        std::weak_ptr<const std::string> warm = old;
        (void)a.snapshot();
        old.reset();
        a = {};
        b = {};
        manager.trim(4);
        check(!warm.expired() && cold.expired(), "LRU eviction order");
    }
    std::cout << "Asset leases, dependency reload, eviction and packing passed\n";
    return 0;
} catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
