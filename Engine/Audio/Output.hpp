#pragma once

#include "Audio/Mixer.hpp"

#include <memory>

namespace be::audio {

// What the device's callback has needed since it was last asked.
struct OutputLoad {
    float share = 0;   // Of one processor core, on average.
    float busiest = 0; // The slowest call, as a share of the time its samples last.
    int late = 0;      // Calls slower than that, or a gap between two calls. Each may be heard.
    float seconds = 0; // Of sound delivered.
};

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
    OutputLoad load(); // From one thread.

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace be::audio
