#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <vector>

namespace be::audio {

// A short sound decoded into memory, as interleaved 16-bit samples.
struct Clip {
    std::vector<int16_t> samples;
    uint32_t channels = 1; // 1 or 2. Only mono clips can be placed in the world.
    uint32_t rate = 48000;
    size_t frames() const { return samples.size() / channels; }
    float seconds() const { return float(frames()) / float(rate); }
};

// WAV (8, 16, 24 and 32-bit integer or 32-bit float) or Ogg Vorbis, told apart
// by content. Throws std::runtime_error naming what is wrong.
Clip loadClip(const std::filesystem::path& file);
Clip decodeClip(std::span<const std::byte> bytes);
// Averages a stereo clip into one channel.
Clip mixdown(Clip clip);

// Reads an Ogg Vorbis file a piece at a time, for music and long ambience.
class VorbisFile final {
public:
    // Throws std::runtime_error when the file is missing or not Vorbis.
    explicit VorbisFile(const std::filesystem::path& file);
    ~VorbisFile();
    VorbisFile(VorbisFile&&) noexcept;
    VorbisFile& operator=(VorbisFile&&) noexcept;
    uint32_t channels() const;
    uint32_t rate() const;
    uint64_t frames() const;
    // Fills stereo frames and returns how many. Fewer than asked means the end.
    size_t read(std::span<float> stereo);
    void seek(uint64_t frame);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace be::audio
