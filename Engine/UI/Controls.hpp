#pragma once
#include "UI/Navigation.hpp"
#include <cstddef>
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
