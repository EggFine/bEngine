#pragma once

#include "Audio/Mixer.hpp"

#include <memory>

namespace be::audio {

// Sends a mixer to the default playback device and keeps its files read ahead
// on a thread of its own. Missing audio hardware is nonfatal: `available` is
// then false and nothing calls the mixer.
class Output final {
public:
    explicit Output(Mixer&); // The mixer must outlive this.
    ~Output();
    Output(const Output&) = delete;
    Output& operator=(const Output&) = delete;
    bool available() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace be::audio
