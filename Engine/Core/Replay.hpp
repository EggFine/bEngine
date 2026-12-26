#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace be {
// Binary-safe state patches for a stream with a known preceding revision.
std::string difference(std::string_view previous, std::string_view current);
std::optional<std::string> patched(std::string_view previous, std::string_view patch, size_t limit);

// The application supplies authoritative state and an event type, not a
// function to rerun. A seek therefore has no effects on the live simulation.
class Replay {
  public:
    static constexpr size_t MaxBytes = 32 * 1024 * 1024, MaxFrames = 65536, MaxFrameBytes = 1024 * 1024;
    static constexpr size_t Interval = 32;
    struct Mark {
        uint32_t kind{}, milliseconds{};
    };
    bool append(std::string_view state, Mark);
    [[nodiscard]] size_t size() const { return records_.size(); }
    [[nodiscard]] Mark mark(size_t index) const { return records_.at(index).mark; }
    [[nodiscard]] const std::string& latest() const { return last_; }
    [[nodiscard]] std::string frame(size_t index) const;
    [[nodiscard]] std::string encode() const;
    static std::optional<Replay> decode(std::string_view);

  private:
    struct Record {
        Mark mark;
        std::string bytes;
    };
    std::vector<Record> records_;
    std::string last_;
    size_t bytes_ = 8;
};
} // namespace be
