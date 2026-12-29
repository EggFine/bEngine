#include "Assets/AssetManager.hpp"
#include "Assets/Pack.hpp"
#include "Core/File.hpp"
#include <algorithm>
#include <condition_variable>
#include <deque>
#include <map>
#include <stdexcept>
#include <thread>

namespace be {
namespace fs = std::filesystem;
namespace {
struct Stamp {
    fs::file_time_type when{};
    uintmax_t bytes{};
    bool operator==(const Stamp&) const = default;
};
Stamp stamp(const fs::path& path) {
    std::error_code ec;
    const auto t = fs::last_write_time(path, ec);
    if (ec) return {};
    return {t, fs::file_size(path, ec)};
}
using Dependencies = std::map<fs::path, Stamp>;
} // namespace

void assets::Slot::touch() {
    static std::atomic<uint64_t> clock{};
    touched.store(++clock, std::memory_order_relaxed);
}
std::string AssetSource::read(const std::string& relative) const {
    if (relative.empty()) return read_(name_);
    if (fromUtf8(relative).has_root_path() || relative.front() == '\\') throw std::invalid_argument("Absolute dependency");
    return read_(assets::assetName(pathText(fromUtf8(name_).parent_path() / fromUtf8(relative))));
}

struct AssetManager::Impl {
    using Key = std::pair<std::type_index, std::string>;
    struct Entry {
        std::shared_ptr<assets::Slot> slot = std::make_shared<assets::Slot>();
        Dependencies deps;
        size_t bytes{};
    };
    AssetOptions options;
    std::mutex lock;
    std::condition_variable_any wake;
    std::condition_variable idle;
    std::map<std::type_index, Decode> loaders;
    std::map<Key, Entry> entries;
    std::deque<Key> queue;
    size_t busy{}, used{};
    std::mutex packLock;
    std::shared_ptr<const assets::Pack> pack;
    Stamp packedAt;
    std::vector<std::jthread> threads;

    explicit Impl(AssetOptions o) : options(std::move(o)) {
        if (options.workers == 0 || options.workers > 64) throw std::invalid_argument("Invalid asset worker count");
        options.root = fs::weakly_canonical(fs::absolute(options.root));
        if (!options.pack.empty()) options.pack = fs::absolute(options.pack);
        for (unsigned i = 0; i < options.workers; ++i)
            threads.emplace_back([this](std::stop_token stop) { work(stop); });
    }
    // A decoder may read images in parallel. Serialize dependency publication
    // and cold pack indexing separately, leaving file reads outside both locks.
    std::string read(const std::string& name, Dependencies& deps, std::mutex& dependencyLock) {
        const auto path = options.root / fromUtf8(name);
        const auto relative = fs::weakly_canonical(path).lexically_relative(options.root);
        if (relative.empty() || *relative.begin() == "..") throw std::invalid_argument("Asset outside mount");
        const auto remember = [&](const fs::path& file, Stamp version) {
            std::lock_guard guard(dependencyLock);
            deps.try_emplace(file, version);
        };
        remember(path, stamp(path));
        if (options.pack.empty() || fs::exists(path)) return readFile(path, options.maxFile);
        const auto when = stamp(options.pack);
        remember(options.pack, when);
        std::shared_ptr<const assets::Pack> archive;
        {
            std::lock_guard guard(packLock);
            if (!pack || packedAt != when) {
                pack = std::make_shared<const assets::Pack>(options.pack);
                packedAt = when;
            }
            archive = pack;
        }
        return archive->read(name, options.maxFile);
    }
    // Hold lock. Busy entries have a worker or pending job, and a live
    // snapshot must not cause a second decode of the same asset.
    static bool pinned(const Entry& e) {
        return e.slot.use_count() > 1 || e.slot->value.use_count() > 1;
    }
    void evict() {
        if (used <= options.budget && options.budget) return;
        std::vector<decltype(entries)::iterator> cold;
        for (auto it = entries.begin(); it != entries.end(); ++it)
            if (!it->second.slot->busy && !pinned(it->second)) cold.push_back(it);
        std::ranges::sort(cold, {}, [](auto it) { return it->second.slot->touched.load(); });
        for (auto it : cold) {
            if (used <= options.budget && options.budget) break;
            used -= it->second.bytes;
            entries.erase(it);
        }
    }
    void schedule(const Key& key, Entry& entry) {
        queue.push_back(key);
        std::lock_guard guard(entry.slot->lock);
        entry.slot->busy = true;
        ++busy;
        wake.notify_one();
    }
    void work(std::stop_token stop) {
        for (;;) {
            std::unique_lock guard(lock);
            if (!wake.wait(guard, stop, [&] { return !queue.empty(); })) return;
            Key key = std::move(queue.front());
            queue.pop_front();
            auto& entry = entries.at(key);
            const auto& decode = loaders.at(key.first);
            guard.unlock();
            Dependencies deps;
            assets::Result result{};
            std::string error;
            try {
                AssetSource src;
                src.name_ = key.second;
                std::mutex reading;
                src.read_ = [&](const std::string& name) { return read(name, deps, reading); };
                result = decode(src);
            } catch (const std::exception& e) {
                error = e.what();
            } catch (...) {
                error = "Unknown asset decoder failure";
            }
            guard.lock();
            {
                std::lock_guard slotLock(entry.slot->lock);
                if (result.value) {
                    used -= entry.bytes;
                    entry.bytes = result.bytes;
                    used += entry.bytes;
                    entry.deps = std::move(deps);
                    entry.slot->value = std::move(result.value);
                    ++entry.slot->revision;
                } else {
                    for (const auto& [path, revision] : deps) entry.deps[path] = revision;
                }
                entry.slot->error = std::move(error);
                entry.slot->busy = false;
            }
            evict();
            if (--busy == 0) idle.notify_all();
        }
    }
};

AssetManager::AssetManager(AssetOptions options) : impl_(std::make_unique<Impl>(std::move(options))) {
    loader<std::string>([](const AssetSource& src) {
        auto data = src.read();
        const size_t size = data.size();
        return Decoded<std::string>{std::move(data), size};
    });
}
AssetManager::~AssetManager() { wait(); }
void AssetManager::bind(std::type_index type, Decode decode) {
    std::lock_guard guard(impl_->lock);
    if (!impl_->loaders.emplace(type, std::move(decode)).second) throw std::logic_error("Duplicate asset decoder");
}
std::shared_ptr<assets::Slot> AssetManager::request(std::type_index type, const std::string& name) {
    std::lock_guard guard(impl_->lock);
    if (!impl_->loaders.contains(type)) throw std::invalid_argument("Missing asset decoder");
    const auto [it, fresh] = impl_->entries.try_emplace({type, assets::assetName(name)});
    auto result = it->second.slot;
    result->touch();
    if (fresh) impl_->schedule(it->first, it->second);
    impl_->evict();
    return result;
}
void AssetManager::trim(size_t budget) {
    std::lock_guard guard(impl_->lock);
    impl_->options.budget = budget;
    impl_->evict();
}
void AssetManager::wait() {
    std::unique_lock guard(impl_->lock);
    impl_->idle.wait(guard, [&] { return impl_->busy == 0; });
}
size_t AssetManager::poll() {
    std::lock_guard guard(impl_->lock);
    impl_->evict();
    size_t count = 0;
    std::map<fs::path, Stamp> seen;
    for (auto& [key, entry] : impl_->entries) {
        if (entry.slot->busy) continue;
        bool changed = false;
        for (auto& [path, previous] : entry.deps) {
            auto [it, fresh] = seen.try_emplace(path);
            if (fresh) it->second = stamp(path);
            if (previous != it->second) {
                // A failed decode may stop before it reaches this dependency.
                // Consume this change once, while still watching for repairs.
                previous = it->second;
                changed = true;
            }
        }
        if (changed) {
            impl_->schedule(key, entry);
            ++count;
        }
    }
    return count;
}
AssetManager::Stats AssetManager::stats() const {
    std::lock_guard guard(impl_->lock);
    Stats s{impl_->entries.size(), impl_->used, impl_->busy};
    for (const auto& item : impl_->entries) s.pinned += Impl::pinned(item.second);
    return s;
}
} // namespace be
