#pragma once

#include "Modules/VisualNovel/Playback.hpp"

namespace be::vn {
enum class AdvanceResult { Revealed, Advanced, AwaitingChoice, Finished };

// The client handles stage changes and calls Playback::enter after Advanced.
inline AdvanceResult advanceDialogue(Story& story, Playback& playback) {
    if (!playback.revealed()) {
        playback.reveal();
        return AdvanceResult::Revealed;
    }
    if (story.current().terminal()) return AdvanceResult::Finished;
    if (!story.current().choices.empty()) return AdvanceResult::AwaitingChoice;
    story.advance();
    return AdvanceResult::Advanced;
}
} // namespace be::vn
