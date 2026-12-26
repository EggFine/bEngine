#include "Core/Replay.hpp"
#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

namespace be {
namespace {
void put(std::string& out, uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back(char((v >> (8 * i)) & 255));
}
uint32_t take(std::string_view& str) {
    uint32_t v{};
    for (int i = 0; i < 4; ++i) v |= uint32_t(uint8_t(str[i])) << (8 * i);
    str.remove_prefix(4);
    return v;
}
bool bounds(size_t previous, std::string_view change, size_t limit, size_t& next) {
    if (change.size() < 8) return false;
    const size_t a = take(change), b = take(change);
    if (a > previous || b > previous - a || a + b > limit || change.size() > limit - (a + b)) return false;
    next = a + b + change.size();
    return true;
}
} // namespace
std::string difference(std::string_view prev, std::string_view current) {
    const auto common = std::min(prev.size(), current.size());
    if (common > std::numeric_limits<uint32_t>::max()) throw std::length_error("Oversized state patch");
    size_t a = 0, b = 0;
    while (a < common && prev[a] == current[a]) ++a;
    while (b < common - a && prev[prev.size() - b - 1] == current[current.size() - b - 1]) ++b;
    std::string out;
    put(out, uint32_t(a));
    put(out, uint32_t(b));
    out.append(current.substr(a, current.size() - a - b));
    return out;
}
std::optional<std::string> patched(std::string_view prev, std::string_view change, size_t limit) {
    size_t n;
    if (!bounds(prev.size(), change, limit, n)) return {};
    const auto a = take(change), b = take(change);
    std::string out;
    out.reserve(n);
    out.append(prev.substr(0, a));
    out.append(change);
    out.append(prev.substr(prev.size() - b));
    return out;
}
bool Replay::append(std::string_view state, Mark mark) {
    if (state.size() > MaxFrameBytes || size() >= MaxFrames) return false;
    auto bytes = size() % Interval == 0 ? std::string(state) : difference(last_, state);
    if (bytes.size() + 12 > MaxBytes - bytes_) return false;
    bytes_ += 12 + bytes.size();
    records_.push_back({mark, std::move(bytes)});
    last_ = state;
    return true;
}
std::string Replay::frame(size_t index) const {
    if (index >= size()) throw std::out_of_range("Invalid replay frame");
    const auto start = index - index % Interval;
    std::string state = records_[start].bytes;
    for (size_t i = start + 1; i <= index; ++i) state = patched(state, records_[i].bytes, MaxFrameBytes).value();
    return state;
}
std::string Replay::encode() const {
    std::string out = "BER1";
    out.reserve(bytes_);
    put(out, uint32_t(size()));
    for (const auto& r : records_) {
        put(out, r.mark.kind);
        put(out, r.mark.milliseconds);
        put(out, uint32_t(r.bytes.size()));
        out.append(r.bytes);
    }
    return out;
}
std::optional<Replay> Replay::decode(std::string_view s) {
    if (s.size() < 8 || s.size() > MaxBytes || !s.starts_with("BER1")) return {};
    Replay result;
    result.bytes_ = s.size();
    s.remove_prefix(4);
    const auto count = take(s);
    if (count > MaxFrames || count > s.size() / 12) return {};
    size_t previous = 0;
    for (size_t i = 0; i < count; ++i) {
        if (s.size() < 12) return {};
        const Mark mark{take(s), take(s)};
        const auto n = take(s);
        if (n > s.size()) return {};
        const auto record = s.substr(0, n);
        s.remove_prefix(n);
        if (i % Interval == 0) {
            if (n > MaxFrameBytes) return {};
            previous = n;
        } else if (!bounds(previous, record, MaxFrameBytes, previous))
            return {};
        result.records_.push_back({mark, std::string(record)});
    }
    if (!s.empty()) return {};
    if (count) result.last_ = result.frame(count - 1);
    return result;
}
} // namespace be
