#include "RHI/Vulkan/Rooms.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>

namespace be::vulkan {
namespace {
constexpr float Cell = 4; // Metres. So small that hardly ever more than four buildings meet in one.
uint32_t bits(float x) { return std::bit_cast<uint32_t>(x); }
} // namespace

RoomTable::RoomTable(Context& ctx)
    : device_(*ctx.device), light_(ctx, vk::BufferUsageFlagBits::eStorageBuffer, vk::DeviceSize(256) << 10), map_(Header) {
    for (auto& m : maps_) m = std::make_unique<Buffer>(ctx, MapWords * sizeof(uint32_t), vk::BufferUsageFlagBits::eStorageBuffer, Access::Stream);
}

uint32_t RoomTable::add(const RoomLight& in) {
    const auto id = next_++;
    auto& h = houses_[id];
    h.light = {};
    h.light.origin = in.origin, h.light.turn = in.turn;
    h.light.low = in.low, h.light.high = in.high;
    h.light.storeys = in.storeys, h.light.across = in.across;
    h.light.roofOffset = in.roofOffset;
    h.light.roofMargin = in.roofMargin;
    h.count = uint32_t(in.words.size());
    if (h.count) {
        if (const auto hole = free_.take(h.count)) h.first = *hole;
        else {
            h.first = free_.takeTail(used_);
            used_ = h.first + h.count;
        }
        light_.reserve(vk::DeviceSize(used_) * sizeof(uint32_t));
        light_.write(vk::DeviceSize(h.first) * sizeof(uint32_t), in.words.data(), in.words.size() * sizeof(uint32_t));
    }
    map_.clear();
    return id;
}

void RoomTable::remove(uint32_t id, uint64_t frame) {
    const auto it = houses_.find(id);
    if (it == houses_.end()) return;
    if (it->second.count) retired_.push_back({frame, it->second.first, it->second.count});
    houses_.erase(it);
    map_.clear();
}

void RoomTable::clear() {
    invalidateBindings();
    houses_.clear();
    retired_.clear();
    free_ = {};
    used_ = 0;
    map_.clear();
}

void RoomTable::recycle(uint64_t frame) {
    std::erase_if(retired_, [&](const Retired& r) {
        if (frame < r.frame + FramesInFlight + 1) return false;
        free_.give(r.first, r.count);
        return true;
    });
}

bool RoomTable::flush(vk::CommandBuffer cmd, Buffer& staging, vk::DeviceSize& at, uint64_t frame) {
    light_.release(frame);
    if (!light_.pending()) return false;
    light_.flush(cmd, staging, at, frame);
    return true;
}

// Which buildings stand over each cell of the ground around all of them.
void RoomTable::draw() {
    ++version_;
    map_.assign(Header, 0);
    glm::vec2 low(std::numeric_limits<float>::max()), high(-low);
    struct Stand { glm::vec2 middle, half, across, along, reach; float margin{}; };
    std::vector<std::pair<uint32_t, Stand>> stands;
    stands.reserve(std::min(houses_.size(),Most));
    for (const auto& [id, h] : houses_) {
        const auto& l = h.light;
        if (!h.count || stands.size() == Most) continue;
        const glm::vec2 x{l.turn.x, -l.turn.y}, z{l.turn.y, l.turn.x}; // Its axes in the world.
        const glm::vec3 middle = (l.low + l.high) * .5f, size = l.high - l.low;
        Stand s{glm::vec2(l.origin.x, l.origin.z) + x * middle.x + z * middle.z, glm::vec2(size.x, size.z) * .5f + .01f, x, z, {}};
        s.margin = l.roofMargin;
        s.reach = glm::abs(x) * (s.half.x+s.margin) + glm::abs(z) * (s.half.y+s.margin);
        low = glm::min(low, s.middle - s.reach), high = glm::max(high, s.middle + s.reach);
        stands.emplace_back(uint32_t(stands.size() + 1), s);
        const uint32_t record[HouseWords]{bits(l.origin.x), bits(l.origin.y), bits(l.origin.z), bits(l.turn.x), bits(l.turn.y),
                                          bits(l.low.x), bits(l.low.y), bits(l.low.z), bits(size.x), bits(size.y), bits(size.z),
                                          h.first, l.storeys, l.across, bits(float(l.storeys) / std::max(size.y, .01f)),
                                          l.roofOffset ? h.first + l.roofOffset : 0u};
        map_.insert(map_.end(), std::begin(record), std::end(record));
    }
    if (stands.empty()) return;
    const glm::vec2 span = high - low;
    float cell = Cell;
    glm::uvec2 count;
    for (;; cell *= 1.25f) {
        count = glm::uvec2(glm::floor(span / cell)) + 1u;
        if (uint64_t(count.x) * count.y <= MostCells) break;
    }
    map_[0] = bits(low.x), map_[1] = bits(low.y), map_[2] = bits(1 / cell), map_[3] = count.x | count.y << 16;
    map_.resize(Header + HouseWords * 256 + size_t(count.x) * count.y);
    uint32_t* cells = map_.data() + Header + HouseWords * 256;
    // Rooms get priority over protruding canopies in a crowded cell.
    for (bool margin : {false,true}) for (const auto& [name, s] : stands) {
        if (margin && s.margin<=0) continue;
        const auto from = glm::uvec2(glm::max((s.middle - s.reach - low) / cell, 0.f));
        const auto to = glm::min(glm::uvec2(glm::max((s.middle + s.reach - low) / cell, 0.f)), count - 1u);
        for (uint32_t z = from.y; z <= to.y; ++z)
            for (uint32_t x = from.x; x <= to.x; ++x) {
                const glm::vec2 d = low + (glm::vec2(x, z) + .5f) * cell - s.middle;
                const float half = cell * .5f * (std::abs(s.across.x) + std::abs(s.across.y));
                const float outside=std::max(std::abs(glm::dot(d,s.across))-s.half.x,std::abs(glm::dot(d,s.along))-s.half.y)-half;
                if ((outside>0)!=margin || outside>s.margin) continue;
                uint32_t& names = cells[size_t(z) * count.x + x];
                for (uint32_t k = 0; k < 32; k += 8)
                    if (!(names >> k & 255)) { names |= name << k; break; }
            }
    }
}

void RoomTable::bind(uint32_t frame, vk::DescriptorSet set) {
    // Multiple houses can arrive or leave between frames. Rebuild once
    // from the final list. Even a map with no houses has a nonempty header.
    if (map_.empty()) draw();
    auto& map = *maps_[frame];
    if (written_[frame] != version_) {
        map.write(map_.data(), map_.size() * sizeof(uint32_t));
        written_[frame] = version_;
    }
    // Per-slot maps have stable buffers. Renew descriptors after light
    // table growth or material replacement, not on every map write.
    if(bound_[frame]==set&&lighting_[frame]==light_.handle())return;
    bound_[frame]=set;
    lighting_[frame]=light_.handle();
    const vk::DescriptorBufferInfo mapInfo(map.handle(), 0, VK_WHOLE_SIZE), lightInfo(light_.handle(), 0, VK_WHOLE_SIZE);
    device_.updateDescriptorSets({vk::WriteDescriptorSet(set, MapBinding, 0, 1, vk::DescriptorType::eStorageBuffer, nullptr, &mapInfo),
                                  vk::WriteDescriptorSet(set, LightBinding, 0, 1, vk::DescriptorType::eStorageBuffer, nullptr, &lightInfo)}, {});
}

} // namespace be::vulkan
