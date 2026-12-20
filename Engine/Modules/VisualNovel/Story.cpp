#include "Modules/VisualNovel/Story.hpp"
#include "Core/Utf8.hpp"

#include <algorithm>
#include <charconv>
#include <sstream>
#include <stdexcept>

namespace be::vn {
namespace {
using View = std::string_view;

View trim(View s) {
    const auto start = s.find_first_not_of(" \t\r");
    if (start == View::npos) return {};
    return s.substr(start, s.find_last_not_of(" \t\r") - start + 1);
}

bool identifier(View s) {
    // Resource keys are names, never paths supplied by the script or save.
    return !s.empty() && s != "-" &&
        s.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") == View::npos;
}

[[noreturn]] void error(size_t line, View reason) {
    throw std::runtime_error("Script line " + std::to_string(line) + ": " + std::string(reason));
}

void apply(Stage& stage, const Stage& changes) {
    auto update = [](std::string& key, const std::string& change) {
        if (change == "-") key.clear();
        else if (!change.empty()) key = change;
    };
    update(stage.background, changes.background);
    update(stage.music, changes.music);
    update(stage.chapter, changes.chapter);
    update(stage.date, changes.date);
    update(stage.viewpoint, changes.viewpoint);
    if (changes.camera) stage.camera = changes.camera;
    for (size_t i = 0; i < stage.portraits.size(); ++i)
        update(stage.portraits[i], changes.portraits[i]);
}

void cue(Page& page, View key, View value, size_t line) {
    auto& s = page.changes;
    if (key == "turn") {
        if (value.empty() || !page.turn.empty()) error(line, "Empty or duplicate turn label");
        page.turn = value;
        return;
    }
    if (key == "camera") {
        Framing f;
        std::string extra;
        std::istringstream values{std::string(value)};
        if (s.camera || !(values >> f.zoom >> f.x >> f.y) || (values >> extra) ||
            !(f.zoom >= 1 && f.zoom <= 4 && f.x >= 0 && f.x <= 1 && f.y >= 0 && f.y <= 1))
            error(line, "Expected camera zoom(1..4) x(0..1) y(0..1)");
        s.camera = f;
        return;
    }
    if (key == "chapter" || key == "date" || key == "viewpoint") {
        auto& label = key == "chapter" ? s.chapter : key == "date" ? s.date : s.viewpoint;
        if (value.empty() || !label.empty()) error(line, "Empty or duplicate stage label");
        label = value;
        return;
    }
    std::string* slot = nullptr;
    if (key == "bg") slot = &s.background;
    else if (key == "left") slot = &s.portraits[0];
    else if (key == "center") slot = &s.portraits[1];
    else if (key == "right") slot = &s.portraits[2];
    else if (key == "music") slot = &s.music;
    else if (key == "voice") slot = &page.voice;
    else if (key == "sound") slot = &page.sound;
    else error(line, "Unknown command");
    const bool clear = value == "-" && key != "voice" && key != "sound";
    if (!identifier(value) && !clear) error(line, "Invalid asset name");
    if (!slot->empty()) error(line, "Duplicate cue");
    *slot = value;
}
} // namespace

Story Story::parse(View source) {
    Story story;
    if (source.starts_with("\xef\xbb\xbf")) source.remove_prefix(3);
    size_t line = 0;
    std::vector<size_t> headers;
    bool ended = false;
    while (!source.empty()) {
        ++line;
        const auto split = source.find('\n');
        auto s = trim(source.substr(0, split));
        source.remove_prefix(split == View::npos ? source.size() : split + 1);
        if (s.empty() || s.front() == '#') continue;
        try {
            utf8::count(s);
        } catch (const std::invalid_argument&) {
            error(line, "Invalid UTF-8");
        }
        if (s.find('\0') != View::npos) error(line, "Unexpected NUL");
        if (story.name_.empty()) {
            if (!s.starts_with("story ") || !identifier(trim(s.substr(6)))) error(line, "Expected story ID");
            story.name_ = trim(s.substr(6));
        } else if (s.front() == '[') {
            if (s.back() != ']' || !identifier(s.substr(1, s.size() - 2))) error(line, "Invalid page ID");
            std::string id(s.substr(1, s.size() - 2));
            if (!story.ids_.emplace(id, story.pages_.size()).second) error(line, "Duplicate page ID");
            if (!story.pages_.empty()) {
                auto& prev = story.pages_.back();
                if (!ended && prev.terminal()) prev.next = id;
            }
            headers.push_back(line);
            story.pages_.emplace_back().id = std::move(id);
            ended = false;
        } else {
            if (story.pages_.empty()) error(line, "Expected [page]");
            auto& p = story.pages_.back();
            if (ended) error(line, "Unexpected command after end");
            if (s.starts_with("? ")) {
                auto pos = s.rfind("->");
                if (pos == View::npos || !p.next.empty()) error(line, "Expected ? caption -> target");
                auto caption = trim(s.substr(2, pos - 2));
                auto target = trim(s.substr(pos + 2));
                if (caption.empty() || !identifier(target)) error(line, "Invalid choice");
                p.choices.push_back({std::string(caption), std::string(target)});
            } else if (s == "end" || s.starts_with("->")) {
                if (!p.terminal()) error(line, "Conflicting routes");
                if (s == "end") ended = true;
                else {
                    p.next = trim(s.substr(2));
                    if (!identifier(p.next)) error(line, "Invalid jump");
                }
            } else if (auto pipe = s.find('|'); pipe != View::npos) {
                if (!p.text.empty()) error(line, "Multiple lines of dialogue on one page");
                p.speaker = trim(s.substr(0, pipe));
                p.text = trim(s.substr(pipe + 1));
                if (p.text.empty()) error(line, "Empty dialogue");
            } else {
                auto space = s.find_first_of(" \t");
                if (space == View::npos) error(line, "Expected asset or dialogue");
                cue(p, s.substr(0, space), trim(s.substr(space)), line);
            }
        }
    }
    if (story.pages_.empty()) error(line, "Empty story");
    for (size_t i = 0; i < story.pages_.size(); ++i) {
        const auto& p = story.pages_[i];
        if (!p.turn.empty() && p.next.empty()) error(headers[i], "A turn label needs a single continuation");
        if (p.text.empty()) error(headers[i], "Missing dialogue");
        if (!p.next.empty() && !story.ids_.contains(p.next)) error(headers[i], "Unknown jump target");
        for (const auto& choice : p.choices)
            if (!story.ids_.contains(choice.target)) error(headers[i], "Unknown choice target");
    }
    story.restart();
    return story;
}

void Story::visit(size_t index) {
    history_.push_back(index);
    apply(stage_, pages_[index].changes);
}

void Story::restart() {
    stage_ = {};
    history_.clear();
    ambiguous_.clear();
    visit(0);
}

Stage Story::stageAt(size_t index) const {
    if (index >= history_.size()) throw std::out_of_range("Unknown history position");
    Stage stage;
    for (size_t i = 0; i <= index; ++i) apply(stage, pages_[history_[i]].changes);
    return stage;
}

bool Story::rewind(size_t index) {
    if (index >= history_.size()) return false;
    stage_ = stageAt(index);
    history_.resize(index + 1);
    std::erase_if(ambiguous_, [&](const auto& edge) { return edge.first >= index; });
    return true;
}

bool Story::advance() {
    if (current().next.empty()) return false;
    visit(ids_.at(current().next));
    return true;
}

bool Story::choose(size_t index) {
    if (index >= current().choices.size()) return false;
    const auto& choices = current().choices;
    const auto& target = choices[index].target;
    if (std::count_if(choices.begin(), choices.end(), [&](const Choice& c) { return c.target == target; }) > 1)
        ambiguous_[history_.size() - 1] = index;
    visit(ids_.at(target));
    return true;
}

std::string_view Story::choiceAt(size_t i) const {
    if (i >= history_.size()-1) return {};
    const auto& choices = pages_[history_[i]].choices;
    if (auto it = ambiguous_.find(i); it != ambiguous_.end()) return choices[it->second].caption;
    const auto& target = pages_[history_[i+1]].id;
    std::string_view caption;
    for (const auto& c : choices) if (c.target == target) {
        if (!caption.empty()) return {}; // Legacy save with an unknowable selection.
        caption = c.caption;
    }
    return caption;
}

std::string Story::snapshot() const {
    std::string save = (ambiguous_.empty() ? "bVN1 " : "bVN2 ") + name_ + " " +
                       std::to_string(history_.size()) + "\n";
    for (size_t i = 0; i < history_.size(); ++i) {
        save += pages_[history_[i]].id;
        if (auto it = ambiguous_.find(i); it != ambiguous_.end()) save += "@" + std::to_string(it->second);
        save += '\n';
    }
    return save;
}

void Story::restore(View data) {
    std::istringstream input{std::string(data)};
    std::string tag, id;
    size_t count = 0;
    if (!(input >> tag >> id >> count) || (tag != "bVN1" && tag != "bVN2") ||
        id != name_ || !count || count > data.size())
        throw std::runtime_error("Incompatible save header");
    Stage stage;
    std::vector<size_t> route;
    std::unordered_map<size_t,size_t> choices;
    for (size_t i = 0; i < count; ++i) {
        if (!(input >> id)) throw std::runtime_error("Invalid save page");
        if (const auto at = id.find('@'); tag == "bVN2" && at != std::string::npos) {
            size_t selected{};
            const auto end = id.data() + id.size();
            const auto value = std::from_chars(id.data()+at+1, end, selected);
            if (value.ec != std::errc{} || value.ptr != end || i + 1 == count)
                throw std::runtime_error("Invalid saved choice");
            choices.emplace(i, selected);
            id.resize(at);
        }
        if (!ids_.contains(id)) throw std::runtime_error("Invalid save page");
        auto index = ids_.at(id);
        if (i == 0) {
            if (index != 0) throw std::runtime_error("Wrong starting page");
        } else {
            const auto& prev = pages_[route.back()];
            if (auto edge = choices.find(i-1); edge != choices.end() &&
                (edge->second >= prev.choices.size() || prev.choices[edge->second].target != id))
                throw std::runtime_error("Mismatched saved choice");
            if (prev.next != id && std::none_of(prev.choices.begin(), prev.choices.end(),
                    [&](const Choice& c) { return c.target == id; }))
                throw std::runtime_error("Saved route no longer exists");
        }
        route.push_back(index);
        apply(stage, pages_[index].changes);
    }
    if (input >> id) throw std::runtime_error("Unexpected trailing save data");
    if (tag == "bVN2" && choices.empty()) throw std::runtime_error("Missing saved choice information");
    history_ = std::move(route);
    ambiguous_ = std::move(choices);
    stage_ = std::move(stage);
}

} // namespace be::vn
