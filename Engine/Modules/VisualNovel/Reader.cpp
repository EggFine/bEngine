#include "Modules/VisualNovel/Reader.hpp"
#include "Core/File.hpp"

#include <algorithm>
#include <chrono>
#include <sstream>
#include <utility>

namespace be::vn {
namespace {
namespace fs = std::filesystem;
constexpr size_t maxFile = 8 * 1024 * 1024;

// Stable across builds. A changed line under an old ID must stop read-only skip.
uint64_t fingerprint(const Page& page) {
    uint64_t value = 14695981039346656037ull;
    auto add = [&](std::string_view s) {
        for (unsigned char c : s) value = (value ^ c) * 1099511628211ull;
        value = (value ^ 0xffu) * 1099511628211ull;
    };
    add(page.id); add(page.speaker); add(page.text); add(page.turn);
    for (const auto& choice : page.choices) { add(choice.caption); add(choice.target); }
    return value;
}
} // namespace

Reader::Reader(Story story, ReaderOptions options)
    : story_(std::move(story)), options_(std::move(options)), playback_(options_.timing),
      memory_(options_.manualSlots + 1), times_(memory_.size()) {
    readMarks();
    playback_.enter(story_.current());
    fingerprint_ = fingerprint(story_.current());
    seenOnEntry_ = seen_.contains(fingerprint_);
}

fs::path Reader::file(size_t slot) const {
    return options_.profile / (slot ? "slot" + std::to_string(slot) + ".sav" : "auto.sav");
}
fs::path Reader::markFile() const { return options_.profile / (story_.name() + ".read"); }

void Reader::readMarks() {
    if (options_.profile.empty()) return;
    try {
        if (!fs::exists(markFile())) return;
        std::istringstream in(be::readFile(markFile(), maxFile));
        std::string header, story, tail;
        size_t count{};
        if (!(in >> header >> story >> count) || header != "bRead1" || story != story_.name()
            || count > maxFile / 2) return;
        std::set<uint64_t> valid;
        for (size_t i = 0; i < count; ++i) {
            uint64_t value{};
            if (!(in >> std::hex >> value)) return;
            valid.insert(value);
        }
        if (!(in >> tail)) seen_ = std::move(valid);
    } catch (const std::exception&) { storageError_ = true; }
}

void Reader::markIfComplete() {
    if (!playback_.revealed() || !seen_.insert(fingerprint_).second || options_.profile.empty()) return;
    try {
        std::ostringstream out;
        out << "bRead1 " << story_.name() << ' ' << seen_.size() << '\n' << std::hex;
        for (auto key : seen_) out << key << '\n';
        fs::create_directories(options_.profile);
        be::writeFileReplacing(markFile(), out.str());
    } catch (const std::exception&) { storageError_ = true; }
}

void Reader::entered(bool restored) {
    ++revision_;
    const auto& page = story_.current();
    fingerprint_ = fingerprint(page);
    seenOnEntry_ = seen_.contains(fingerprint_);
    // Stop before Playback::enter can reveal an unseen line in skip mode.
    if (playback_.mode() == Mode::Skip && !seenOnEntry_) pause();
    playback_.enter(page, restored);
    choosing_ = restored && !page.choices.empty();
    markIfComplete();
    autoSave();
}

void Reader::restart() {
    pause();
    story_.restart();
    entered();
}

AdvanceResult Reader::advance() {
    if (playback_.mode() != Mode::Manual) pause();
    auto result = advanceDialogue(story_, playback_);
    if (result == AdvanceResult::Revealed) markIfComplete();
    else if (result == AdvanceResult::Advanced) entered();
    else if (result == AdvanceResult::AwaitingChoice) choosing_ = true;
    return result;
}

bool Reader::choose(size_t index) {
    if (!choosing_ || !story_.choose(index)) return false;
    entered();
    return true;
}

bool Reader::toggle(Mode mode) {
    if ((mode == Mode::Skip && !canSkip()) || (mode == Mode::Auto && !canAuto())) return false;
    playback_.toggle(mode);
    markIfComplete();
    return true;
}

bool Reader::tick(float dt, bool voicePlaying, float textRate, float autoRate) {
    if (choosing_) return false;
    const bool next = playback_.tick(dt, voicePlaying, textRate, autoRate);
    markIfComplete();
    if (!next || !story_.advance()) return false;
    entered();
    return true;
}

size_t Reader::logSize() const {
    return story_.history().size() - (playback_.revealed() ? 0 : 1);
}

bool Reader::rewind(size_t visit) {
    if (visit >= logSize() || !story_.rewind(visit)) return false;
    entered(true);
    return true;
}

std::vector<LogEntry> Reader::log(size_t first, size_t count) const {
    std::vector<LogEntry> entries;
    const auto visits = story_.history();
    if (first >= logSize()) return entries;
    const size_t end = first + std::min(count, logSize() - first);
    for (size_t i = first; i < end; ++i) {
        const auto& p = story_.pages()[visits[i]];
        entries.push_back({i, p.speaker, p.text, std::string(story_.choiceAt(i)), story_.stageAt(i)});
    }
    return entries;
}

bool Reader::write(size_t slot) {
    if (slot >= slotCount()) return false;
    try {
        auto snapshot = story_.snapshot();
        if (snapshot.size() > maxFile) return false;
        if (options_.profile.empty()) memory_[slot] = std::move(snapshot);
        else {
            fs::create_directories(options_.profile);
            be::writeFileReplacing(file(slot), snapshot);
        }
        times_[slot] = std::time(nullptr);
        return true;
    } catch (const std::exception&) { return false; }
}

void Reader::autoSave() { if (!write(0)) storageError_ = true; }
bool Reader::save(size_t slot) { return slot > 0 && write(slot); }

bool Reader::restoreSlot(size_t slot, Story& preview) const {
    const auto data = options_.profile.empty() ? memory_.at(slot) : be::readFile(file(slot), maxFile);
    try {
        preview.restore(data);
        return false;
    } catch (const std::runtime_error&) {
        // Opt in by listing every ID in an earlier linear release. Never
        // accept an arbitrary last-page ID as evidence of a valid route.
        for (const auto& legacy : options_.legacy) {
            std::istringstream in(data);
            std::string tag, name, id, extra;
            size_t n = 0;
            if (!(in >> tag >> name >> n) || tag != "bVN1" || name != legacy.name ||
                n == 0 || n > legacy.pages.size()) continue;
            size_t i = 0;
            while (i < n && (in >> id) && id == legacy.pages[i]) ++i;
            if (i != n || (in >> extra)) continue;
            preview.restart();
            for (size_t j = 0; j < preview.pages().size(); ++j) {
                if (preview.current().id == id) return true;
                if (!preview.advance()) break;
            }
        }
        throw;
    }
}

Bookmark Reader::inspect(size_t slot) const {
    Bookmark info;
    if (slot >= slotCount()) return info;
    try {
        if (options_.profile.empty() ? memory_[slot].empty() : !fs::exists(file(slot))) return info;
        Story preview = story_;
        info.migrated = restoreSlot(slot, preview);
        info.speaker = preview.current().speaker;
        info.text = preview.current().text;
        info.stage = preview.stage();
        info.modified = times_[slot];
        if (!options_.profile.empty()) {
            using namespace std::chrono;
            const auto age = fs::file_time_type::clock::now() - fs::last_write_time(file(slot));
            info.modified = system_clock::to_time_t(system_clock::now() - duration_cast<system_clock::duration>(age));
        }
        info.state = SlotState::Available;
    } catch (const std::exception&) { info.state = SlotState::Invalid; }
    return info;
}

bool Reader::load(size_t slot) {
    if (slot >= slotCount()) return false;
    try {
        Story restored = story_;
        restoreSlot(slot, restored);
        story_ = std::move(restored);
    } catch (const std::exception&) { return false; }
    entered(true);
    return true;
}

} // namespace be::vn
