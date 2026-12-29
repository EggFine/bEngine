#pragma once
#include <cstdint>

namespace be::net {
// A host owns the generation, allowed seat and fallback. Clients send the
// generation they saw. Opening another choice invalidates a delayed reply.
struct Decision {
    uint64_t generation{};
    int seat{};
    int fallback{};
    float seconds{};
    bool accepts(int sender, uint64_t revision) const { return sender == seat && generation == revision; }
    bool expired(float elapsed) const { return seconds > 0 && elapsed >= seconds; }
};
} // namespace be::net
