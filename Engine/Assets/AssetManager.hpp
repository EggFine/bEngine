#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <typeindex>
#include <utility>
#include <vector>

namespace be {

// A decoder can read sibling files (including other directories below the
// mount). Every read, even a missing file, becomes a reload dependency.
class AssetSource {
public:
    const std::string& name() const { return name_; }
    std::string read(const std::string& relative = {}) const;

private:
    friend class AssetManager;
    std::string name_;
    std::function<std::string(const std::string&)> read_;
};

template<class T> struct Decoded {
    T value;
    size_t bytes; // Charge for the decoded object, including owned buffers.
};

namespace assets {
struct Slot {
    mutable std::mutex lock;
    std::shared_ptr<const void> value;
    std::string error;
    uint64_t revision = 0;
    bool busy = true;
    std::atomic<uint64_t> touched{};
    void touch();
};
struct Result {
    std::shared_ptr<const void> value;
    size_t bytes;
};
} // namespace assets

// Copyable leases. A snapshot stays valid across reload, trim and manager
// destruction. Check version() to rebuild a dependent GPU resource.
template<class T> class AssetHandle {
public:
    AssetHandle() = default;
    explicit operator bool() const { return bool(slot_); }
    bool operator==(const AssetHandle&) const = default;
    std::shared_ptr<const T> snapshot() const {
        if (!slot_) return {};
        std::lock_guard guard(slot_->lock);
        slot_->touch();
        return std::static_pointer_cast<const T>(slot_->value);
    }
    bool ready() const { return bool(snapshot()); }
    bool loading() const {
        if (!slot_) return false;
        std::lock_guard guard(slot_->lock);
        return slot_->busy;
    }
    std::string error() const {
        if (!slot_) return {};
        std::lock_guard guard(slot_->lock);
        return slot_->error;
    }
    uint64_t version() const {
        if (!slot_) return 0;
        std::lock_guard guard(slot_->lock);
        return slot_->revision;
    }

private:
    friend class AssetManager;
    explicit AssetHandle(std::shared_ptr<assets::Slot> slot) : slot_(std::move(slot)) {}
    std::shared_ptr<assets::Slot> slot_;
};

struct AssetOptions {
    std::filesystem::path root = ".";
    std::filesystem::path pack; // Optional. Loose files override entries in the pack.
    size_t budget = 256u << 20;
    size_t maxFile = 512u << 20;
    unsigned workers = 2;
};

class AssetManager {
public:
    explicit AssetManager(AssetOptions = {});
    ~AssetManager();
    AssetManager(const AssetManager&) = delete;
    AssetManager& operator=(const AssetManager&) = delete;

    // Register once per type, before requesting it. Decoders run on workers.
    // std::string is built in and preserves arbitrary binary bytes.
    template<class T> void loader(std::function<Decoded<T>(const AssetSource&)> decode) {
        bind(typeid(T), [decode = std::move(decode)](const AssetSource& src) {
            auto data = decode(src);
            return assets::Result{std::make_shared<const T>(std::move(data.value)), data.bytes};
        });
    }
    template<class T> AssetHandle<T> loadAsync(const std::string& name) {
        return AssetHandle<T>(request(typeid(T), name));
    }
    // Poll once per watch interval on the owning thread. Reload failure keeps
    // the previous value and revision. wait() is for loading screens and tools.
    size_t poll();
    void wait();
    void trim(size_t budget);
    struct Stats { size_t entries{}, bytes{}, busy{}, pinned{}; };
    Stats stats() const;

private:
    using Decode = std::function<assets::Result(const AssetSource&)>;
    void bind(std::type_index, Decode);
    std::shared_ptr<assets::Slot> request(std::type_index, const std::string&);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace be
