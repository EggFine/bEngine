#pragma once

#include <array>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace be::vn {

struct Framing {
    float zoom = 1, x = .5f, y = .5f;
    bool operator==(const Framing&) const = default;
};

struct Stage {
    std::string background;
    std::array<std::string, 3> portraits; // Left, center, right.
    std::string music;
    std::string chapter, date, viewpoint;
    std::optional<Framing> camera;
    bool operator==(const Stage&) const = default;
};

struct Choice {
    std::string caption, target;
};

struct Page {
    std::string id, speaker, text;
    Stage changes; // Empty inherits the previous value. A dash clears it.
    std::string voice, sound; // One-shot cues, never inherited.
    std::string next;
    std::vector<Choice> choices;
    std::string turn; // Optional explicit, manual continuation label.
    bool terminal() const { return next.empty() && choices.empty(); }
};

// No renderer, audio device, time source or filesystem dependency. History
// contains page indices in visit order, including the current page.
class Story {
public:
    static Story parse(std::string_view source);
    const std::string& name() const { return name_; }
    const Page& current() const { return pages_[history_.back()]; }
    const Stage& stage() const { return stage_; }
    std::span<const Page> pages() const { return pages_; }
    std::span<const size_t> history() const { return history_; }
    bool advance();
    bool choose(size_t index);
    void restart();
    // Zero-based visit, not script position. Discards only the later path.
    bool rewind(size_t visitIndex);
    Stage stageAt(size_t visitIndex) const;
    std::string_view choiceAt(size_t visitIndex) const;

    // Restores only a valid route through this script, with a strong guarantee
    // on parse/validation failure. The same format is used for hot reload.
    std::string snapshot() const;
    void restore(std::string_view data);

private:
    Story() = default;
    std::string name_;
    std::vector<Page> pages_;
    std::unordered_map<std::string, size_t> ids_;
    std::vector<size_t> history_;
    // Only needed when a destination alone cannot identify a chosen caption.
    std::unordered_map<size_t, size_t> ambiguous_;
    Stage stage_;
    void visit(size_t index);
};

} // namespace be::vn
