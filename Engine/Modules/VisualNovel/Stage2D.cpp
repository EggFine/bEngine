#include "Modules/VisualNovel/ReaderUI.hpp"
#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace be::vn {
void ReaderUI::preload(const Stage& s) {
    auto ensure = [&](const std::string& id) {
        if (id.empty() || textures_.contains(id)) return;
        const std::string key = "vn:" + std::to_string(reinterpret_cast<uintptr_t>(this)) + ":" + id;
        r_.loadImage(key, root_ / (id + ".png"));
        textures_.emplace(id, key);
    };
    ensure(s.background);
    for (const auto& actor : s.portraits) ensure(actor);
}

void ReaderUI::releaseUnused() {
    std::unordered_set<std::string> keep;
    const auto include = [&](const Stage& s) {
        keep.insert(s.background);
        keep.insert(s.portraits.begin(), s.portraits.end());
    };
    include(stage_);
    if (previous_) include(*previous_);
    for (const auto& slot : slots_) include(slot.stage);
    std::erase_if(textures_, [&](const auto& pair) {
        if (keep.contains(pair.first)) return false;
        r_.unloadImage(pair.second);
        return true;
    });
}

void ReaderUI::scene(Rect2D area, const Stage& s, bool preview) {
    const auto* old = previous_ && !preview && config_.motion ? &*previous_ : nullptr;
    float t = old && style_.transition > 0 ? std::min(1.f, sceneTime_ / style_.transition) : 1;
    t = t * t * (3 - 2 * t);
    auto background = [&](const std::string& id, Framing view, float alpha) {
        const auto opacity = uint8_t(255 * alpha);
        if (id.empty()) { auto c = style_.ink; c.a = opacity; r_.fill(area, c); return; }
        auto& texture = textures_.at(id);
        const auto [w, h] = r_.imageSize(texture);
        const float cover = view.zoom * std::max(area.w / w, area.h / h);
        const float sw = area.w / cover, sh = area.h / cover;
        const Rect2D src{std::max(0.f, w - sw) * view.x, std::max(0.f, h - sh) * view.y, sw, sh};
        r_.image(texture, area, {255, 255, 255, opacity}, 0, false, src);
    };
    auto target = s.camera.value_or(Framing{});
    if (old && old->background != s.background) {
        background(old->background, old->camera.value_or(Framing{}), 1);
        background(s.background, target, t);
    } else {
        if (old) {
            const auto from = old->camera.value_or(Framing{});
            target = {std::lerp(from.zoom, target.zoom, t), std::lerp(from.x, target.x, t),
                      std::lerp(from.y, target.y, t)};
        }
        background(s.background, target, 1);
    }
    // Source rectangles also clip portraits to the miniature when drawing bookmarks.
    constexpr float anchors[]{.285f, .50f, .715f};
    for (size_t i = 0; i < s.portraits.size(); ++i) {
        const auto portrait = [&](const std::string& id, float strength) {
            if (id.empty() || strength <= 0) return;
            const auto& tex = textures_.at(id);
            const auto [w, h] = r_.imageSize(tex);
            const float scale = area.h * style_.portraitHeight / (900.f * h);
            const float left = area.x + anchors[i] * area.w - .5f * w * scale;
            const float top = area.y + area.h * (.032f + .022f * (1 - strength));
            const float x = std::max(area.x, left);
            const float rightEdge = std::min(area.x + area.w, left + scale * w);
            const float height = std::min(h * scale, area.y + area.h - top);
            Rect2D src{(x - left) / scale, 0, (rightEdge - x) / scale, height / scale};
            const auto& names = style_.mirrorOnRight;
            const bool flip = i == 2 && std::find(names.begin(), names.end(), id) != names.end();
            if (flip) src.x = std::max(0.f, w - src.x - src.w);
            r_.image(tex, {x, top, rightEdge - x, height}, {255,255,255,uint8_t(255 * strength)}, 0, flip, src);
        };
        if (old && old->portraits[i] != s.portraits[i]) {
            portrait(old->portraits[i], 1 - t);
            portrait(s.portraits[i], t);
        } else portrait(s.portraits[i], 1);
    }
}
} // namespace be::vn
