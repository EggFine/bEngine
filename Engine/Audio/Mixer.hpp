#pragma once

#include "Audio/Clip.hpp"
#include "Audio/Reverb.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>

namespace be::audio {

enum class Bus : uint8_t { Music, Ambience, Effects, Voice };
inline constexpr int BusCount = 4;

// Names one started sound. Never reused; zero means nothing was started.
using Sound = uint32_t;

// Sound worked out while it is heard, such as rain. The audio callback calls
// `render`, so it must not allocate, lock or wait. What changes it from outside
// goes through atomics.
class Generator {
public:
    virtual ~Generator() = default;
    // Fills both channels, up to 128 frames at a time.
    virtual void render(float* left, float* right, int frames) noexcept = 0;
};

struct Play {
    const Clip* clip = nullptr; // Must outlive the mixer.
    // Instead of a clip. Goes on until it is stopped, and must outlive the
    // mixer too. Ignores pitch, loop and the placement in the world.
    Generator* source = nullptr;
    Bus bus = Bus::Effects;
    float gain = 1;
    float pitch = 1; // Also changes the speed.
    bool loop = false;
    float fadeIn = 0; // Seconds.
    float delay = 0;  // Seconds before it starts.
    int priority = 0; // Higher ones are kept when too many play at once.
    // The rest applies only to sounds placed in the world. Those are heard
    // from a direction, weaker and duller with distance, and need a mono clip.
    bool placed = false;
    Vec3 position, velocity; // Metres, metres per second.
    float near = 1.5f;       // Full level up to here, then half per doubling.
    float far = 80;          // Silent from here on.
    float occlusion = 0;     // 0 free, 1 behind a thick wall.
    float reverb = 1;        // How much of it reaches the surroundings.
    bool travel = false;     // Starts late by the time sound takes to arrive.
};

struct Listener {
    Vec3 position, velocity;
    Vec3 forward{0, 0, -1}, up{0, 1, 0};
};

struct MixerStats {
    Tail tail;         // What the surroundings came to.
    int playing = 0;   // Every sound under way, heard or not.
    int heard = 0;     // Those computed in the last block.
    int refused = 0;   // Sounds and changes lost because a table was full.
    int starved = 0;   // Blocks in which a file was not read in time.
    float peak = 0;    // Before the limiter, since the last call.
    float duck = 0;    // 0 to 1.
};

// Mixes many sounds into one stereo signal at 48 kHz.
//
// Three threads may take part, one each: the owner calls everything up to
// `feed`, a helper calls `feed` to read files ahead, and the audio callback
// calls `render`, which never allocates, locks or touches a file. Without a
// device all of it can run on one thread, which is how the tests hear it.
class Mixer final {
public:
    static constexpr int Rate = 48000, Block = 128;
    static constexpr int MaxPlaying = 256, MaxHeard = 64, MaxStreams = 8, MaxMade = 320;

    Mixer();
    ~Mixer();
    Mixer(const Mixer&) = delete;
    Mixer& operator=(const Mixer&) = delete;

    Sound play(const Play&);
    // Plays a clip made for this one occasion, such as a computed footstep.
    // The mixer keeps it until it has been heard. `how.clip` is ignored.
    Sound play(Clip&& made, Play how);
    // Plays an Ogg Vorbis file while reading it. `clip` and the placement in
    // the world are ignored. Throws when the file cannot be opened.
    Sound stream(const std::filesystem::path& file, const Play& how);
    void stop(Sound, float fade = .03f);
    void stopAll(float fade = .1f);
    void move(Sound, Vec3 position, Vec3 velocity = {});
    void occlude(Sound, float amount);
    void tune(Sound, float gain, float pitch = 1);
    bool playing(Sound) const;

    void listener(const Listener&);
    // What the rays found around the listener. Every placed sound echoes from
    // it. Call it as often as the rays are cast: the change always glides.
    void surroundings(const Surroundings&);
    void master(float gain);
    void volume(Bus, float gain);
    void mono(bool);
    MixerStats stats();

    void feed();
    void render(float* stereo, int frames) noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace be::audio
