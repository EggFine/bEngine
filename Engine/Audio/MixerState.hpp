#pragma once

// Private to the mixer: what its two source files share.
#include "Audio/Mixer.hpp"

#include <array>
#include <atomic>
#include <mutex>
#include <optional>

namespace be::audio {

struct Command {
    enum class Kind : uint8_t { Play, Stop, StopAll, Move, Occlude, Tune, Listener, Surroundings, Master, Volume, Mono };
    Kind kind{};
    Sound id = 0;
    int slot = -1; // Of the file being streamed or the surroundings, or the bus.
    int made = -1; // Of a clip the mixer owns.
    float a = 0, b = 0;
    Play play{};
    Listener listener{};
};

// One writer, one reader, no locks.
class CommandQueue {
public:
    bool push(const Command& c) {
        const auto at = head_.load(std::memory_order_relaxed);
        if (at - tail_.load(std::memory_order_acquire) == Size) return false;
        cells_[at % Size] = c;
        head_.store(at + 1, std::memory_order_release);
        return true;
    }
    const Command* front() const {
        const auto at = tail_.load(std::memory_order_relaxed);
        return at == head_.load(std::memory_order_acquire) ? nullptr : &cells_[at % Size];
    }
    void pop() { tail_.store(tail_.load(std::memory_order_relaxed) + 1, std::memory_order_release); }

private:
    static constexpr uint32_t Size = 1024;
    std::array<Command, Size> cells_;
    std::atomic<uint32_t> head_{}, tail_{};
};

// A file being read ahead. The owner opens it, `feed` fills the ring, the
// callback empties it and marks it done, and `feed` closes it again.
struct FileSlot {
    enum State : int { Free, Active, Done };
    static constexpr size_t Ring = 1 << 15; // Frames, about 0.7 s.
    std::atomic<int> state{Free};
    std::optional<VorbisFile> file; // Guarded by Mixer::Impl::files.
    bool loop = false;
    float step = 1;
    std::vector<float> ring = std::vector<float>(Ring * 2);
    std::atomic<size_t> written{}, taken{};
    std::atomic<bool> ended{};
    void fill(size_t most);
};

// A clip handed over with the call that plays it. The callback marks it done,
// and the owner's thread frees it when it needs the slot again.
struct MadeSlot {
    std::atomic<bool> busy{};
    Clip clip;
};

// Surroundings on their way to the callback.
struct PlaceSlot {
    std::atomic<bool> busy{};
    Surroundings what;
    Tail tail;
};

struct Voice {
    Sound id = 0;
    Play play;
    int file = -1, made = -1;
    double at = 0;    // Frame in the clip, or fraction between two streamed frames.
    double wait = 0;  // Frames until it starts.
    float level = 0, slope = 0; // Fade in and out.
    bool leaving = false, fresh = true;
    float score = 0;
    bool heard = false;
    // Values at the end of the last block. Each block glides to the next ones.
    struct Glide {
        float gain = 0, send = 0, step = 1, dull = 1;
        std::array<float, 2> lag{}, bright{1, 1};
    } now;
    // What the filters keep: the way here, each ear's shadow, and the last
    // frames for the ear that hears them later.
    float first = 0, second = 0;
    std::array<float, 2> low{};
    std::array<float, 40> past{};
};

struct Mixer::Impl {
    // Owner and helper side.
    CommandQueue queue;
    Sound last = 0;
    std::mutex files;
    std::array<FileSlot, MaxStreams> slots;
    std::array<MadeSlot, MaxMade> clips;
    std::array<PlaceSlot, 4> places;
    Tail tail;
    std::atomic<int> refused{}, starved{}, playing{}, heard{};
    std::atomic<float> peak{}, duckLevel{};
    std::atomic<Sound> started{};
    std::array<std::atomic<Sound>, MaxPlaying> live{};
    Sound send(Command);

    // Callback side.
    std::array<Voice, MaxPlaying> voices;
    Listener ears;
    Vec3 right{1, 0, 0}, up{0, 1, 0}, forward{0, 0, -1};
    float masterGain = 1, masterNow = 1;
    std::array<float, BusCount> busGain{1, 1, 1, 1};
    bool single = false;

    struct Space {
        Reverb reverb{Rate};
        float in = 0, out = 0; // Levels, gliding to the targets below.
        float inTarget = 0, outTarget = 0, inStep = 0, outStep = 0;
    };
    std::array<Space, 2> spaces;
    int place = 0;
    Tail aim; // What the reverb should become.
    Echoes echoes{Rate};

    using Channel = std::array<float, Block>;
    std::array<std::array<Channel, 2>, BusCount> bus;
    Channel wet;
    std::array<Channel, 2> mixed, held, ready;
    float duck = 0, limit = 1, heldNeed = 1;
    int left = 0; // Frames of `ready` not handed out yet.

    void obey(const Command&) noexcept;
    void start(const Command&) noexcept;
    void finish(Voice&) noexcept;
    void release(int file, int made) noexcept;
    Voice* find(Sound) noexcept;
    float reach(const Voice&) const noexcept;
    void choose() noexcept;
    void sound(Voice&) noexcept;
    void sing(Voice&, const Voice::Glide& target) noexcept;
    void read(Voice&, float gainTarget, float stepTarget) noexcept;
    void hum(Voice&, float gainTarget) noexcept;
    void enter() noexcept;
    void reverberate() noexcept;
    void block() noexcept;
};

} // namespace be::audio
