#pragma once

#include <cstdint>
#include <deque>
#include <utility>

namespace be {
// Single-owner FIFO. Draining takes a snapshot so events enqueued by handlers
// always belong to the next batch. No callbacks or object addresses in the data.
template <class T> class Events {
  public:
    struct Entry {
        std::uint64_t sequence;
        T payload;
    };
    std::uint64_t emit(T payload) {
        pending_.push_back({++sequence_, std::move(payload)});
        return sequence_;
    }
    [[nodiscard]] bool empty() const { return pending_.empty(); }
    [[nodiscard]] std::deque<Entry> drain() { return std::exchange(pending_, {}); }
    void clear() { pending_.clear(); }

  private:
    std::uint64_t sequence_{};
    std::deque<Entry> pending_;
};
} // namespace be
