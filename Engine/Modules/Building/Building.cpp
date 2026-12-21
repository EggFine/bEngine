#include "Modules/Building/Plan.hpp"

namespace be::building {

Building generateWalkUp(const Request&);
Building generateSelfBuilt(const Request&);

uint32_t generatorVersion() { return GeneratorVersion; }

const char* name(RoomType t) {
    static constexpr const char* names[RoomTypes] = {"stair", "living", "bedroom", "kitchen", "bath", "hall", "dining", "shop", "storage"};
    return int(t) < RoomTypes ? names[int(t)] : "?";
}

Building generate(const Request& req) {
    const Plot& p = req.plot;
    if (p.width <= 0 || p.depth <= 0 || p.width % Grid || p.depth % Grid) return {};
    switch (req.kind) {
    case Kind::WalkUp: return generateWalkUp(req);
    case Kind::SelfBuilt: return generateSelfBuilt(req);
    default: return {};
    }
}

std::vector<int32_t> split(det::Rng& rng, int32_t total, int32_t count, int32_t least) {
    std::vector<int32_t> parts(size_t(count), least);
    for (int32_t left = total - count * least; left > 0; --left) ++parts[rng.below(uint32_t(count))];
    return parts;
}

} // namespace be::building
