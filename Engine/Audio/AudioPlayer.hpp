#pragma once

#include <filesystem>
#include <memory>

namespace be {

enum class Channel { Music, Voice, Effect };

// One independent WAV stream per channel. Missing audio hardware is nonfatal.
class AudioPlayer final {
public:
    AudioPlayer();
    ~AudioPlayer();
    bool available() const;
    bool play(Channel, const std::filesystem::path& file, bool loop = false);
    bool playing(Channel) const;
    void stop(Channel);
    void volume(Channel, float gain);
    void mute(bool);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace be
