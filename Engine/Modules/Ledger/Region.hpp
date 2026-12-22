#pragma once

#include "Modules/Ledger/Ledger.hpp"

#include <map>
#include <memory>
#include <string>
#include <string_view>

// The records of one region, in memory and as the bytes of a file. Only the
// ledger itself uses this.
namespace be::ledger {

using Page = std::map<Key, Record>; // Of one chunk.

struct Region {
    RegionPos pos;
    std::map<uint8_t, std::shared_ptr<Page>> pages; // By `chunkIn`. None is empty.
};

// Which chunk of its region: along X first.
constexpr uint8_t chunkIn(world::ChunkPos c) {
    return uint8_t(world::floorMod(c.z, RegionChunks) * RegionChunks + world::floorMod(c.x, RegionChunks));
}
constexpr world::ChunkPos chunkOf(RegionPos r, uint8_t index) {
    return {r.x * RegionChunks + index % RegionChunks, r.z * RegionChunks + index / RegionChunks};
}

// A sum over the bytes that no torn or altered file keeps.
uint64_t digest(std::string_view bytes);

// Little endian on every machine, and always the same bytes for the same records.
std::string encode(const Region&, const Origin&);
// Throws `std::runtime_error` with the reason when anything about it is wrong.
Region decode(std::string_view bytes, const Origin&, RegionPos);
// Whether a file is all there, whatever is in it.
bool whole(std::string_view bytes);

} // namespace be::ledger
