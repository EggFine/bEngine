#pragma once
#include "UI/Navigation.hpp"
#include <cstddef>
#include <limits>
#include <optional>
#include <vector>

namespace be::ui {
// Immediate-mode hit testing with stable application keys. The last submitted
// control wins at overlaps. Rebuild on each frame, keeping keyboard focus.
template <class Key> class Controls {
    struct Area {
        float x, y, w, h;
        Key key;
    };
    std::vector<Area> controls_;
    std::optional<Key> focus_;

  public:
    void begin() { controls_.clear(); }
    void reset() {
        begin();
        focus_.reset();
    }
    void add(float x, float y, float w, float h, Key key) {
        if (w > 0 && h > 0) controls_.push_back({x, y, w, h, key});
    }
    std::optional<Key> hit(float x, float y) const {
        for (auto it = controls_.rbegin(); it != controls_.rend(); ++it)
            if (contains(it->x, it->y, it->w, it->h, x, y)) return it->key;
        return {};
    }
    std::optional<Key> focus() const {
        if (focus_)
            for (const auto& c : controls_)
                if (c.key == *focus_) return focus_;
        return {};
    }
    struct Bounds {
        float x, y, w, h;
    };
    std::optional<Bounds> bounds(const Key& key) const {
        for (auto it = controls_.rbegin(); it != controls_.rend(); ++it)
            if (it->key == key) return Bounds{it->x, it->y, it->w, it->h};
        return {};
    }
    bool select(const Key& key) {
        if (!bounds(key)) return false;
        focus_ = key;
        return true;
    }
    // Move within the forward half-plane, preferring overlapping rows or columns.
    void steer(int dx, int dy) {
        if ((!dx && !dy) || (dx && dy)) return;
        const auto start = focus_ ? bounds(*focus_) : std::nullopt;
        if (!start) {
            move(1);
            return;
        }
        const auto& a = *start;
        float best = std::numeric_limits<float>::max();
        for (const auto& b : controls_) {
            const float x = b.x - a.x + (b.w - a.w) / 2, y = b.y - a.y + (b.h - a.h) / 2;
            const float forward = dx ? (dx > 0 ? x : -x) : (dy > 0 ? y : -y);
            if (forward <= .01f) continue;
            const float side = std::abs(dx ? y : x);
            const float gap = std::max(0.f, side - (dx ? b.h + a.h : b.w + a.w) / 2);
            const float cost = forward + side * .45f + gap * 3 + side * side / std::max(1.f, forward);
            if (cost < best) {
                best = cost;
                focus_ = b.key;
            }
        }
    }
    void blur() { focus_.reset(); }
    void move(int direction) {
        if (controls_.empty()) {
            blur();
            return;
        }
        int i = direction < 0 ? 0 : -1;
        if (focus_)
            for (size_t j = 0; j < controls_.size(); ++j)
                if (controls_[j].key == *focus_) {
                    i = int(j);
                    break;
                }
        focus_ = controls_[wrapFocus(i, direction < 0 ? -1 : 1, 0, int(controls_.size()))].key;
    }
};
struct Grid {
    float x, y, w, h, gap;
    int columns, rows;
    struct Cell {
        float x, y, w, h;
    };
    Cell at(int index) const {
        if (columns < 1 || rows < 1 || index < 0 || index / columns >= rows) return {};
        const float width = (w + gap) / columns, height = (h + gap) / rows;
        return {x + (index % columns) * width, y + (index / columns) * height, width - gap, height - gap};
    }
};
} // namespace be::ui
