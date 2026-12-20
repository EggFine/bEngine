#include "Game.hpp"

#include <algorithm>
#include <cmath>

namespace tide {
namespace {
constexpr Color2D gold{255, 215, 151}, white{255, 252, 242}, mist{208, 223, 229};
constexpr Color2D rule{213, 235, 240, 93}, ink{13, 35, 55, 228};
constexpr Rect2D frame{0, 0, 1280, 720};

Color2D alpha(Color2D c, float a) {
    c.a = uint8_t(std::clamp(a, 0.f, 1.f) * c.a);
    return c;
}

void diamond(be::Renderer2D& r, float x, float y, float size, Color2D c) {
    r.triangle({x - size, y}, {x, y - size}, {x + size, y}, c);
    r.triangle({x - size, y}, {x, y + size}, {x + size, y}, c);
}

void label(be::Renderer2D& r, std::string_view s, Point2D p, be::TextStyle style) {
    auto shadow = style;
    shadow.color = {7, 24, 40, 150};
    r.text(s, {p.x + 1, p.y + 2}, shadow);
    r.text(s, p, style);
}
} // namespace

std::vector<Game::Button> Game::buttons() const {
    if (panel_ != Panel::None) {
        std::vector<Button> items{{{987, 88, 100, 52}, Action::Back}};
        if (panel_ == Panel::History) {
            if (scroll_ + 4 < story_.history().size()) items.push_back({{758, 572, 144, 46}, Action::Older});
            if (scroll_) items.push_back({{922, 572, 144, 46}, Action::Newer});
        } else {
            for (int i = 0; i < optionCount(); ++i)
                items.push_back({{224, 193.f + 123 * i, 832, 100}, Action::Select, i});
        }
        return items;
    }
    std::vector<Button> items{
        {{74, 642, 106, 56}, Action::Auto}, {{190, 642, 106, 56}, Action::Skip},
        {{882, 642, 106, 56}, Action::History}, {{992, 642, 106, 56}, Action::Save},
        {{1102, 642, 106, 56}, Action::Load}, {{1100, 20, 48, 48}, Action::Mute},
        {{1152, 20, 48, 48}, Action::Hide}, {{1204, 20, 48, 48}, Action::Fullscreen}
    };
    const int n = optionCount();
    for (int i = 0; i < n; ++i)
        items.push_back({{90, 261.f + (i - (n - 1) * .5f) * 73, 508, 58}, Action::Select, i});
    if (story_.current().terminal() && revealed())
        items.push_back({{1015, 444, 182, 54}, Action::Restart});
    return items;
}

void Game::paintScene() {
    const auto& stage = story_.stage();
    const float t = transition_ * transition_ * (3 - 2 * transition_);
    auto bg = [&](const std::string& id, float opacity) {
        if (id.empty()) {
            r_.fill(frame, alpha({12, 29, 49}, opacity));
            return;
        }
        auto [w, h] = r_.imageSize(id);
        const float scale = std::max(frame.w / w, frame.h / h);
        r_.image(id, {(frame.w - w * scale) / 2, (frame.h - h * scale) / 2, w * scale, h * scale},
                 alpha({}, opacity));
    };
    if (stage.background != previous_.background && t < 1 && !previous_.background.empty()) {
        bg(previous_.background, 1);
        bg(stage.background, t);
    } else bg(stage.background, 1);

    constexpr float centers[]{320, 640, 866};
    for (size_t i = 0; i < stage.portraits.size(); ++i) {
        const auto& old = previous_.portraits[i];
        const auto& now = stage.portraits[i];
        auto actor = [&](const std::string& id, float opacity) {
            if (id.empty() || opacity <= 0) return;
            auto [w, h] = r_.imageSize(id);
            const float height = 856, width = height * w / h;
            r_.image(id, {centers[i] - width / 2, 30, width, height}, alpha({}, opacity));
        };
        if (old != now && t < 1) {
            actor(old, 1 - t);
            actor(now, t);
        } else actor(now, 1);
    }
}

void Game::paintDialogue() {
    r_.gradient({0, 0, 1280, 124}, {2, 19, 37, 149}, {2, 19, 37, 0});
    // Envelope and two trailing strokes.
    const Color2D paper = gold;
    r_.line({48, 35}, {74, 35}, paper);
    r_.line({48, 35}, {46, 53}, paper);
    r_.line({74, 35}, {72, 53}, paper);
    r_.line({46, 53}, {72, 53}, paper);
    r_.line({48, 35}, {60, 46}, paper);
    r_.line({60, 46}, {74, 35}, paper);
    r_.line({46, 53}, {56, 43}, paper);
    r_.line({72, 53}, {64, 43}, paper);
    r_.line({36, 41}, {43, 41}, paper);
    r_.line({38, 47}, {42, 47}, paper);
    label(r_, "海风来信", {89, 31}, {21, white, 4});
    r_.gradient({0, 336, 1280, 175}, {5, 19, 37, 0}, {5, 19, 37, 194});
    r_.gradient({0, 511, 1280, 209}, {5, 19, 37, 194}, {5, 19, 37, 249});
    const auto& page = story_.current();
    const be::TextStyle name{26, gold, 4};
    float start = 92;
    if (!page.speaker.empty()) {
        label(r_, page.speaker, {91, 455}, name);
        start += r_.measure(page.speaker, name).x + 23;
    }
    r_.line({start, 471}, {start + 82, 471}, alpha(gold, .74f));
    diamond(r_, start + 90, 471, 4, gold);
    const auto count = playback_.visible();
    r_.text(page.text, {93, 509}, {26, {2, 10, 28, 190}, 1, 39}, 1050, count);
    r_.text(page.text, {92, 507}, {26, white, 1, 39}, 1050, count);
    if (revealed() && !page.next.empty()) {
        const float y = 582 + 3 * std::sin(playback_.secondsSinceReveal() * 3);
        r_.triangle({1170, y}, {1188, y}, {1179, y + 9}, gold);
        r_.line({1171, y + 7}, {1179, y + 15}, gold);
        r_.line({1187, y + 7}, {1179, y + 15}, gold);
    }
    r_.line({92, 631}, {1188, 631}, rule);
}

void Game::paintPanel() {
    r_.fill(frame, {3, 12, 28, 141});
    r_.fill({170, 68, 940, 578}, {9, 30, 48, 245});
    r_.fill({170, 68, 940, 2}, gold);
    auto title = panel_ == Panel::History ? "对话回看" : panel_ == Panel::Save ? "保存进度" : "读取进度";
    r_.text(title, {222, 98}, {27, gold, 4});
    r_.line({224, 153}, {1056, 153}, rule);
    if (panel_ == Panel::History) {
        const auto history = story_.history();
        size_t end = history.size() - scroll_;
        size_t first = end > 4 ? end - 4 : 0;
        for (size_t i = first; i < end; ++i) {
            const auto& page = story_.pages()[history[i]];
            const float y = 182 + 96.f * (i - first);
            r_.text(page.speaker.empty() ? "旁白" : page.speaker, {225, y}, {19, gold, 1});
            r_.text(page.text, {335, y}, {19, white, .5f, 26}, 716);
        }
        auto range = std::to_string(first + 1) + " – " + std::to_string(end) + "  /  " + std::to_string(history.size());
        r_.text(range, {225, 587}, {16, mist, 1});
    } else {
        auto tip = panel_ == Panel::Save ? "选择存档位保存当前进度，已有存档将被替换。" : "选择存档位，从保存的对话继续。";
        r_.text(tip, {225, 579}, {17, mist});
    }
}

void Game::icon(Action action, Point2D p, Color2D c) {
    auto at = [&](float x, float y) { return Point2D{p.x + x, p.y + y}; };
    auto line = [&](float a, float b, float x, float y) { r_.line(at(a, b), at(x, y), c); };
    switch (action) {
    case Action::Auto:
        r_.triangle(at(-7, -8), at(-7, 8), at(6, 0), c);
        line(9, -7, 9, 7);
        break;
    case Action::Skip:
        r_.triangle(at(-10, -8), at(-10, 8), at(0, 0), c);
        r_.triangle(at(0, -8), at(0, 8), at(10, 0), c);
        break;
    case Action::History:
        for (float y : {-6.f, 0.f, 6.f}) {
            line(-9, y, -7, y);
            line(-3, y, 10, y);
        }
        break;
    case Action::Save:
    case Action::Load: {
        line(-9, 3, -9, 8);
        line(-9, 8, 9, 8);
        line(9, 8, 9, 3);
        line(0, -10, 0, 3);
        const float y = action == Action::Save ? 3.f : -10.f;
        line(-5, y == 3 ? -2.f : -5.f, 0, y);
        line(5, y == 3 ? -2.f : -5.f, 0, y);
        break;
    }
    case Action::Mute:
        r_.fill({p.x - 10, p.y - 4, 5, 8}, c);
        line(-5, -4, 0, -9);
        line(-5, 4, 0, 9);
        line(0, -9, 0, 9);
        if (muted_ || !audio_.available()) {
            line(4, -4, 11, 4);
            line(4, 4, 11, -4);
        } else {
            line(4, -4, 6, 0);
            line(6, 0, 4, 4);
            line(8, -7, 11, 0);
            line(11, 0, 8, 7);
        }
        break;
    case Action::Hide:
        for (float t : {-1.f, 1.f}) {
            line(-12, 0, -6, 5 * t);
            line(-6, 5 * t, 0, 7 * t);
            line(0, 7 * t, 6, 5 * t);
            line(6, 5 * t, 12, 0);
        }
        diamond(r_, p.x, p.y, 4, c);
        break;
    case Action::Fullscreen:
        for (float x : {-1.f, 1.f}) {
            for (float y : {-1.f, 1.f}) {
                line(x * 10, y * 8, x * 4, y * 8);
                line(x * 10, y * 8, x * 10, y * 2);
            }
        }
        break;
    default: break;
    }
}

void Game::paintButton(Button button) {
    const auto [box, action, i] = button;
    const float x = box.x, y = box.y, mid = box.y + box.h * .5f;
    bool focus = box.contains(cursor_) || (action == Action::Auto && playback_.mode() == Mode::Auto)
        || (action == Action::Skip && playback_.mode() == Mode::Skip);
    const auto c = focus ? gold : white;
    if (action == Action::Select) {
        const bool selected = selected_ == i;
        const auto color = selected ? gold : mist;
        r_.fill(box, selected ? Color2D{19, 55, 74, 247} : ink);
        r_.fill({x, y, selected ? 4.f : 2.f, box.h}, selected ? gold : rule);
        if (panel_ == Panel::None) {
            diamond(r_, x + 31, mid, 5, color);
            r_.text(story_.current().choices[i].caption, {x + 57, mid - 13}, {22, color, 1});
        } else {
            r_.text("0" + std::to_string(i + 1), {x + 34, mid - 16}, {25, color, 2});
            r_.line({x + 99, y + 25}, {x + 99, y + 75}, rule);
            r_.text(slots_[i], {x + 133, mid - 12}, {20, color, 1});
        }
    } else if (action == Action::Mute || action == Action::Hide || action == Action::Fullscreen) {
        icon(action, {x + 25, mid + 1}, {2, 20, 30, 185});
        icon(action, {x + 24, mid}, c);
    } else if (action == Action::Back || action == Action::Older || action == Action::Newer) {
        auto caption = action == Action::Back ? "返回" : action == Action::Older ? "更早的对话" : "更新的对话";
        r_.text(caption, {x + 23, mid - 11}, {18, c, 1});
    } else if (action == Action::Restart) {
        diamond(r_, x + 34, mid, 5, gold);
        label(r_, "再读一次", {x + 62, mid - 12}, {20, c, 2});
    } else {
        auto text = action == Action::Auto ? "自动" : action == Action::Skip ? "快进" :
                    action == Action::History ? "回看" : action == Action::Save ? "存档" : "读档";
        icon(action, {x + 28, mid}, focus ? gold : mist);
        r_.text(text, {x + 49, mid - 11}, {18, focus ? gold : mist, 2});
    }
}

void Game::draw() {
    r_.begin();
    paintScene();
    if (hidden_) return;
    if (panel_ == Panel::None) paintDialogue();
    else paintPanel();
    for (auto b : buttons()) paintButton(b);
    if (noticeTime_ > 0) {
        const be::TextStyle style{18, gold, 1};
        const float w = r_.measure(notice_, style).x;
        r_.fill({616 - w / 2, 27, w + 48, 45}, ink);
        r_.text(notice_, {640 - w / 2, 38}, style);
    }
}

} // namespace tide
