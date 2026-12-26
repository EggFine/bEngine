#include "Modules/BuildingKit/Storage.hpp"

#include "Core/Deterministic.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace be::building::kit {
namespace {
constexpr float Size = .02f;   // Of a cell.
constexpr float Step = .012f;  // Between samples of a triangle.
constexpr float Level = .005f; // What stands on several cells needs them this even.
constexpr float Overhead = 1.3f, High = 1.45f; // Higher than that, nobody looks on top.
} // namespace

std::vector<float> allOpen(const FurnitureModel& model) {
    std::vector<float> out(model.parts.size());
    for (size_t k = 0; k < out.size(); ++k) {
        const FurniturePart& p = model.parts[k];
        if (p.opens == Opens::Turns) out[k] = 1;
        if (p.opens != Opens::Slides) continue;
        if (p.slide.x != 0) {
            // Slide the right leaf over the left one: the shelves are on
            // the right, the tall hanging space on the left.
            out[k] = p.slide.x < 0 ? 1.f : 0.f;
            continue;
        }
        int above = 0;
        for (const FurniturePart& o : model.parts)
            above += o.opens == Opens::Slides && o.slide.z > 0 && std::abs(o.position.x - p.position.x) < .05f && o.position.y > p.position.y + .01f;
        out[k] = std::min(1.f, .5f + .25f * float(above));
    }
    return out;
}

glm::ivec2 Storage::cellAt(float x, float z) const { return glm::ivec2(glm::floor((glm::vec2(x, z) - low_) / Size)); }
const Storage::Cell* Storage::cell(int x, int z) const {
    return x < 0 || z < 0 || x >= size_.x || z >= size_.y ? nullptr : &cells_[size_t(z) * size_t(size_.x) + size_t(x)];
}

Storage::Storage(const Library& library, const FurnitureModel& model, std::span<const float> open) {
    struct Point { glm::vec3 at; Sample is; };
    std::vector<Point> points;
    for (size_t k = 0; k < model.parts.size(); ++k) {
        const FurniturePart& p = model.parts[k];
        const Shape& shape = library.shapes()[p.shape];
        const float by = k < open.size() ? open[k] : 0;
        const glm::vec3 origin = p.position + (p.opens == Opens::Slides ? p.slide * by : glm::vec3(0));
        const float angle = p.opens == Opens::Turns ? p.turn * by : 0;
        const glm::vec2 turn(std::cos(angle), std::sin(angle));
        for (const Range& r : shape.ranges)
            for (uint32_t i = r.firstIndex; i + 2 < r.firstIndex + r.indexCount; i += 3) {
                std::array<glm::vec3, 3> v;
                float up = 0;
                for (uint32_t c = 0; c < 3; ++c) {
                    const Vertex& from = shape.vertices[shape.indices[i + c]];
                    v[c] = origin + rotate(turn, from.position);
                    up += from.normal.y / 3;
                    if (!k) front_ = std::max(front_, v[c].z);
                }
                const Sample is{0, up > .9f, r.surface == Surface::Glass, p.opens != Opens::Not};
                // From the corner between its two shorter sides, so that a sliver gets few.
                const std::array<float, 3> across{glm::length(v[2] - v[1]), glm::length(v[0] - v[2]), glm::length(v[1] - v[0])};
                std::ranges::rotate(v, v.begin() + (std::ranges::max_element(across) - across.begin()));
                const glm::vec3 a = v[1] - v[0], b = v[2] - v[0];
                const int m = std::max(1, int(std::ceil(glm::length(a) / Step))), n = std::max(1, int(std::ceil(glm::length(b) / Step)));
                for (int s = 0; s <= m; ++s)
                    for (int t = 0; t <= n && s * n + t * m <= m * n; ++t) points.push_back({v[0] + a * (float(s) / float(m)) + b * (float(t) / float(n)), is});
            }
    }
    if (points.empty()) return;
    glm::vec2 high(points[0].at.x, points[0].at.z);
    low_ = high;
    for (const Point& p : points) low_ = glm::min(low_, {p.at.x, p.at.z}), high = glm::max(high, {p.at.x, p.at.z});
    size_ = glm::ivec2((high - low_) / Size) + 1;
    cells_.resize(size_t(size_.x) * size_t(size_.y));
    for (const Point& p : points) {
        const glm::ivec2 c = glm::min(cellAt(p.at.x, p.at.z), size_ - 1);
        Sample s = p.is;
        s.y = p.at.y;
        cells_[size_t(c.y) * size_t(size_.x) + size_t(c.x)].push_back(s);
    }
    for (int z = 0; z < size_.y; ++z)
        for (int x = 0; x < size_.x; ++x) {
            Cell& c = cells_[size_t(z) * size_t(size_.x) + size_t(x)];
            // Below the body there is the floor.
            if (low_.y + (float(z) + .5f) * Size < front_) c.push_back({0, true, false, false});
            std::ranges::sort(c, {}, &Sample::y);
            const auto same = [](const Sample& a, const Sample& b) { return b.y - a.y < .001f && a.up == b.up && a.clear == b.clear; };
            const auto rest = std::ranges::unique(c, same);
            c.erase(rest.begin(), rest.end());
        }
}

bool Storage::fits(glm::vec3 at, glm::vec2 half, float tall) const {
    const glm::ivec2 a = cellAt(at.x - half.x, at.z - half.y), b = cellAt(at.x + half.x, at.z + half.y);
    int held = 0;
    for (int z = a.y; z <= b.y; ++z)
        for (int x = a.x; x <= b.x; ++x) {
            const Cell* c = cell(x, z);
            if (!c) return false;
            bool on = false;
            for (auto s = std::ranges::lower_bound(*c, at.y - Level, {}, &Sample::y); s != c->end() && s->y < at.y + tall; ++s) {
                if (s->y > at.y + Level) return false;
                on |= s->up;
            }
            held += on;
        }
    return held * 5 >= (b.x - a.x + 1) * (b.y - a.y + 1) * 4;
}
// By somebody who stands before it, bends down or crouches.
bool Storage::seen(glm::vec3 at, float tall) const {
    const glm::vec3 to(at.x, at.y + tall * .8f, at.z);
    for (const float height : {1.6f, 1.1f, .35f}) {
        const glm::vec3 way = to - glm::vec3(0, height, front_ + .75f);
        const float length = glm::length(way);
        bool free = true;
        for (float t = .04f; t < length && free; t += .01f) {
            const glm::vec3 p = to - way * (t / length);
            const glm::ivec2 k = cellAt(p.x, p.z);
            const Cell* c = cell(k.x, k.y);
            if (!c) continue;
            for (auto s = std::ranges::lower_bound(*c, p.y - .011f, {}, &Sample::y); s != c->end() && s->y < p.y + .011f; ++s) free &= s->clear;
        }
        if (free) return true;
    }
    return false;
}
std::optional<glm::vec3> Storage::put(glm::vec2 half, float tall) {
    struct Place { glm::vec3 at; float worth; };
    std::vector<Place> places;
    for (int z = 0; z < size_.y; z += 2)
        for (int x = 0; x < size_.x; x += 2) {
            const Cell& c = *cell(x, z);
            for (size_t k = 0; k < c.size(); ++k) {
                if (!c[k].up || c[k].clear) continue;
                const float y = c[k].y, over = k + 1 < c.size() ? c.back().y - y : 0;
                const bool inside = c[k].moves || (over > tall && over < Overhead * 2 && std::any_of(c.begin() + std::ptrdiff_t(k) + 1, c.end(), [&](const Sample& s) { return s.y - y < Overhead; }));
                if (!inside && (y < .1f || y > High)) continue;
                const glm::vec3 at(low_.x + (float(x) + .5f) * Size, y, low_.y + (float(z) + .5f) * Size);
                // Not in rank and file.
                const float chance = float(det::child(uint64_t(k), x, z) % 1000) * .001f;
                const float worth = (inside ? 10.f : 0.f) - (y < .02f ? 5.f : 0.f) - std::abs(y - .95f) * .6f - std::max(0.f, front_ - at.z) * 1.2f + chance * .35f;
                places.push_back({at, worth});
            }
        }
    std::ranges::sort(places, std::greater{}, &Place::worth);
    for (const Place& p : places) {
        if (!fits(p.at, half, tall) || !seen(p.at, tall)) continue;
        // It takes that room, with a finger's width around it.
        const glm::ivec2 a = glm::max(cellAt(p.at.x - half.x - .008f, p.at.z - half.y - .008f), glm::ivec2(0)),
                         b = glm::min(cellAt(p.at.x + half.x + .008f, p.at.z + half.y + .008f), size_ - 1);
        for (int z = a.y; z <= b.y; ++z)
            for (int x = a.x; x <= b.x; ++x) {
                Cell& c = cells_[size_t(z) * size_t(size_.x) + size_t(x)];
                for (float y = p.at.y + .008f; y < p.at.y + std::max(tall, .02f); y += .015f) c.push_back({y, false, false, false});
                std::ranges::sort(c, {}, &Sample::y);
            }
        return p.at;
    }
    return std::nullopt;
}

} // namespace be::building::kit
