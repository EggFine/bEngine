#pragma once

#include "Modules/VisualNovel/Dialogue.hpp"

#include <cstdint>
#include <ctime>
#include <filesystem>
#include <set>

namespace be::vn {

// A known, exact linear version of an older story. Only valid prefixes can
// migrate. The destination must be reachable without inventing a choice.
struct LinearVersion {
    std::string name;
    std::vector<std::string> pages;
};

struct ReaderOptions {
    std::filesystem::path profile; // Empty is an isolated, in-memory session.
    size_t manualSlots = 3;
    Timing timing{};
    std::vector<LinearVersion> legacy;
};

enum class SlotState { Empty, Available, Invalid };
struct Bookmark {
    SlotState state{};
    std::string text, speaker;
    Stage stage;
    std::time_t modified{};
    bool migrated{};
};

// One history entry per visit. The choice belongs to the departure page and
// exists only if the player has already followed that edge.
struct LogEntry {
    size_t visit{};
    std::string speaker, text, chosen;
    Stage stage;
};

// Portable, headless controller. The script, save files and read marks have
// independent lifetimes. A slot never imports global read marks from the future.
class Reader {
public:
    explicit Reader(Story, ReaderOptions = {});
    const Story& story() const { return story_; }
    const Playback& playback() const { return playback_; }
    bool choosing() const { return choosing_; }
    bool previouslyRead() const { return seenOnEntry_; }
    bool canSkip() const { return seenOnEntry_ && canAuto(); }
    bool canAuto() const { return !story_.current().next.empty() && story_.current().turn.empty(); }
    bool storageError() const { return storageError_; }
    void clearError() { storageError_ = false; }
    // Increases on a visit, including restart, rewind and load of the same page.
    uint64_t revision() const { return revision_; }

    void restart();
    AdvanceResult advance();
    bool choose(size_t index);
    bool toggle(Mode);
    void pause() { playback_.pause(); }
    bool tick(float dt, bool voicePlaying = false, float textRate = 1, float autoRate = 1);
    bool rewind(size_t visit);
    size_t logSize() const;
    std::vector<LogEntry> log(size_t first, size_t count) const;

    // Slot 0 is reserved for autosave. Empty and malformed files are distinct.
    size_t slotCount() const { return memory_.size(); }
    Bookmark inspect(size_t slot) const;
    bool save(size_t slot);
    bool load(size_t slot);

private:
    Story story_;
    ReaderOptions options_;
    Playback playback_;
    std::vector<std::string> memory_;
    std::vector<std::time_t> times_;
    std::set<uint64_t> seen_;
    uint64_t fingerprint_{}, revision_{};
    bool seenOnEntry_{}, choosing_{}, storageError_{};
    void entered(bool restore = false);
    void markIfComplete();
    void readMarks();
    void autoSave();
    bool write(size_t);
    std::filesystem::path file(size_t) const;
    bool restoreSlot(size_t, Story&) const;
    std::filesystem::path markFile() const;
};

} // namespace be::vn
