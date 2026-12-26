#include "Renderer/RoomLight.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace be {
namespace {
// Per storey a table of cells of one metre. Each names up to four of its rooms
// from 1 on, a byte each, those that cover most of it first.
constexpr uint32_t StoreyWords = 4, RoomWords = 8;
uint32_t halves(float a, float b) { // Two lengths in centimetres.
    const auto cm = [](float x) { return uint32_t(std::clamp(std::lround(x * 100.f), 0l, 65535l)); };
    return cm(a) | cm(b) << 16;
}
} // namespace

RainRoof::RainRoof(std::span<const Slab> slabs) {
    if (slabs.empty()) return;
    low=slabs.front().low;
    glm::vec2 high=slabs.front().high;
    for (const auto& slab : slabs) {
        low=glm::min(low,slab.low);
        high=glm::max(high,slab.high);
    }
    const auto span=high-low;
    step=std::max({step,span.x/384.f,span.y/384.f});
    size=glm::uvec2(glm::ceil(span/step));
    heights.assign(size_t(size.x)*size.y,-1.e6f);
    for (const auto& slab : slabs) {
        const auto from=glm::uvec2(glm::round((slab.low-low)/step));
        const auto to=glm::min(size,glm::uvec2(glm::round((slab.high-low)/step)));
        for (uint32_t z=from.y;z<to.y;++z) for (uint32_t x=from.x;x<to.x;++x) {
            auto& h=heights[z*size.x+x];
            h=std::max(h,slab.height);
        }
    }
}
bool RainRoof::sheltered(glm::vec3 p) const {
    const auto cell=glm::ivec2(glm::floor((glm::vec2(p.x,p.z)-low)/step));
    if (cell.x<0 || cell.y<0 || uint32_t(cell.x)>=size.x || uint32_t(cell.y)>=size.y) return false;
    return p.y+.035f<heights[uint32_t(cell.y)*size.x+uint32_t(cell.x)];
}
void RoomLight::addRoof(const RainRoof& roof) {
    if (empty() || roof.heights.empty()) return;
    if (roofOffset) words.resize(roofOffset);
    roofOffset=uint32_t(words.size());
    const auto highEdge=roof.low+glm::vec2(roof.size)*roof.step;
    roofMargin=std::max({0.f,low.x-roof.low.x,low.z-roof.low.y,highEdge.x-high.x,highEdge.y-high.z})+.35f;
    words.push_back(std::bit_cast<uint32_t>(roof.low.x));
    words.push_back(std::bit_cast<uint32_t>(roof.low.y));
    words.push_back(std::bit_cast<uint32_t>(1.f/roof.step));
    words.push_back(roof.size.x | (roof.size.y<<16));
    for (const auto h : roof.heights) words.push_back(std::bit_cast<uint32_t>(h));
}

uint32_t RoomLight::pack(float level, glm::vec3 towards) {
    // The fourth root keeps steps in dark corners small.
    const auto signedByte = [](float x) { return uint32_t(int(std::lround(std::clamp(x, -1.f, 1.f) * 127.f)) + 128); };
    const auto share = uint32_t(std::lround(std::sqrt(std::sqrt(std::clamp(level, 0.f, 1.f))) * 255.f));
    return signedByte(towards.x) | signedByte(towards.y) << 8 | signedByte(towards.z) << 16 | share << 24;
}

RoomLight::RoomLight(glm::vec3 at, glm::vec2 turned, std::span<const float> floors, std::span<const Room> rooms) : origin(at), turn(turned) {
    if (rooms.empty()) return;
    if (floors.size() < 2 || !std::ranges::is_sorted(floors)) throw std::invalid_argument("Room light needs its storeys in order");
    storeys = uint32_t(floors.size() - 1);
    low = {std::numeric_limits<float>::max(), floors.front(), std::numeric_limits<float>::max()};
    high = {-low.x, floors.back(), -low.z};
    std::vector<std::vector<const Room*>> on(storeys);
    for (const Room& r : rooms) {
        if (r.storey < 0 || uint32_t(r.storey) >= storeys || !r.count.x || !r.count.y || !r.count.z ||
            std::max({r.count.x, r.count.y, r.count.z}) > 255 || r.light.size() != size_t(r.count.x) * r.count.y * r.count.z)
            throw std::invalid_argument("Room light has an impossible room");
        low.x = std::min(low.x, r.low.x), low.z = std::min(low.z, r.low.y);
        // A ground-floor grid can start at a recessed street entrance.
        // Keep the nominal storey heights intact for the other rooms.
        if (r.storey == 0) low.y = std::min(low.y, r.first.y);
        high.x = std::max(high.x, r.high.x), high.z = std::max(high.z, r.high.y);
        if (on[size_t(r.storey)].size() < 255) on[size_t(r.storey)].push_back(&r);
    }
    across = uint32_t(std::ceil(high.x - low.x)) + 1;
    const auto deep = uint32_t(std::ceil(high.z - low.z)) + 1;

    words.assign(size_t(storeys) * StoreyWords, 0);
    for (uint32_t s = 0; s < storeys; ++s) {
        const auto& here = on[s];
        const auto table = uint32_t(words.size());
        words.resize(words.size() + size_t(across) * deep);
        for (uint32_t z = 0; z < deep; ++z)
            for (uint32_t x = 0; x < across; ++x) {
                const glm::vec2 a = glm::vec2(low.x, low.z) + glm::vec2(x, z), b = a + 1.f;
                std::vector<std::pair<float, uint32_t>> found;
                for (uint32_t k = 0; k < here.size(); ++k) {
                    const glm::vec2 size = glm::min(b, here[k]->high) - glm::max(a, here[k]->low);
                    if (size.x > 0 && size.y > 0) found.emplace_back(-size.x * size.y, k + 1);
                }
                std::ranges::sort(found);
                uint32_t names = 0;
                for (size_t k = 0; k < std::min<size_t>(found.size(), 4); ++k) names |= found[k].second << 8 * k;
                words[table + size_t(z) * across + x] = names;
            }
        const auto first = uint32_t(words.size());
        words.resize(words.size() + here.size() * RoomWords);
        for (size_t k = 0; k < here.size(); ++k) {
            const Room& r = *here[k];
            const auto light = uint32_t(words.size());
            words.insert(words.end(), r.light.begin(), r.light.end());
            // Zero is the old grid-only representation. The optional block
            // stores two counts followed by four words per shape (Rooms.slang).
            uint32_t detail = 0;
            if (!r.apertures.empty() || !r.occluders.empty()) {
                if (r.apertures.size() > 65535 || r.occluders.size() > 65535)
                    throw std::invalid_argument("Too many light shapes in a room");
                detail = uint32_t(words.size());
                words.push_back(uint32_t(r.apertures.size()) | uint32_t(r.occluders.size()) << 16);
                const auto unit = [](float v) { return uint32_t(std::lround(std::clamp(v, 0.f, 1.f) * 255)); };
                for (const auto& a : r.apertures) {
                    const auto c = a.middle - low;
                    const uint32_t axis = a.outward.x > .5f ? 0 : a.outward.x < -.5f ? 1 : a.outward.y > 0 ? 2 : 3;
                    words.push_back(halves(c.x, c.z));
                    words.push_back(halves(c.y, a.width));
                    words.push_back(halves(a.height, 0) | axis << 16);
                    words.push_back(unit(a.transmission) | unit(a.horizon) << 8 | unit(a.limit) << 16);
                }
                for (const auto& o : r.occluders) {
                    const auto a = o.low - low, b = o.high - low;
                    words.push_back(halves(a.x, b.x));
                    words.push_back(halves(a.y, b.y));
                    words.push_back(halves(a.z, b.z));
                    words.push_back(unit(o.density));
                }
            }
            const std::array<uint32_t, RoomWords> record{
                halves(r.low.x - low.x, r.high.x - low.x), halves(r.low.y - low.z, r.high.y - low.z),
                halves(r.first.x - low.x, r.last.x - low.x), halves(r.first.z - low.z, r.last.z - low.z),
                halves(r.first.y - low.y, r.last.y - low.y), r.count.x | r.count.y << 8 | r.count.z << 16, light, detail};
            std::ranges::copy(record, words.begin() + std::ptrdiff_t(first + k * RoomWords));
        }
        words[size_t(s) * StoreyWords] = std::bit_cast<uint32_t>(floors[s] - low.y);
        words[size_t(s) * StoreyWords + 1] = table;
        words[size_t(s) * StoreyWords + 2] = first;
    }
}

} // namespace be
