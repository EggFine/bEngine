#include "Audio/Clip.hpp"
#include "Core/File.hpp"

#if defined(_MSC_VER)
#pragma warning(push, 0)
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#pragma GCC diagnostic ignored "-Wpedantic"
#endif
#define STB_VORBIS_NO_PUSHDATA_API
#include <stb_vorbis.c>
// The decoder leaves its single-letter channel names defined.
#undef L
#undef C
#undef R
#if defined(_MSC_VER)
#pragma warning(pop)
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

namespace be::audio {
namespace {

constexpr size_t MaxClipBytes = size_t(256) << 20;

int16_t toShort(float v) { return int16_t(std::lround(std::clamp(v, -1.f, 1.f) * 32767.f)); }

template <class T> T readAt(std::span<const std::byte> bytes, size_t at) {
    if (at > bytes.size() || bytes.size() - at < sizeof(T)) throw std::runtime_error("WAV ends early");
    T value;
    std::memcpy(&value, bytes.data() + at, sizeof(T));
    return value;
}

Clip decodeWav(std::span<const std::byte> bytes) {
    uint16_t format = 0, channels = 0, bits = 0;
    uint32_t rate = 0;
    std::span<const std::byte> data;
    for (size_t at = 12; at + 8 <= bytes.size();) {
        const auto tag = readAt<std::array<char, 4>>(bytes, at);
        const size_t size = readAt<uint32_t>(bytes, at + 4), body = at + 8;
        if (!std::memcmp(tag.data(), "fmt ", 4)) {
            format = readAt<uint16_t>(bytes, body);
            channels = readAt<uint16_t>(bytes, body + 2);
            rate = readAt<uint32_t>(bytes, body + 4);
            bits = readAt<uint16_t>(bytes, body + 14);
            // The extensible header keeps the real format in its GUID.
            if (format == 0xFFFE && size >= 26) format = readAt<uint16_t>(bytes, body + 24);
        } else if (!std::memcmp(tag.data(), "data", 4)) {
            data = bytes.subspan(body, std::min(size, bytes.size() - body));
        }
        at = body + size + (size & 1);
    }
    const bool integer = format == 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32);
    if (!integer && !(format == 3 && bits == 32)) throw std::runtime_error("WAV sample format is not supported");
    if (channels < 1 || channels > 2) throw std::runtime_error("WAV must have one or two channels");
    if (rate < 8000 || rate > 192000) throw std::runtime_error("WAV sample rate is out of range");
    const size_t width = bits / 8;
    Clip clip{.channels = channels, .rate = rate};
    clip.samples.resize(data.size() / (width * channels) * channels);
    if (clip.samples.empty()) throw std::runtime_error("WAV has no samples");
    const auto* p = reinterpret_cast<const uint8_t*>(data.data());
    for (auto& out : clip.samples) {
        if (format == 3) {
            float v;
            std::memcpy(&v, p, 4);
            out = std::isfinite(v) ? toShort(v) : int16_t(0);
        } else if (width == 1) {
            out = int16_t((int(p[0]) - 128) * 256);
        } else {
            // The two highest bytes are the sample at 16 bits.
            out = int16_t(uint16_t(p[width - 2]) | uint16_t(p[width - 1]) << 8);
        }
        p += width;
    }
    return clip;
}

Clip decodeVorbis(std::span<const std::byte> bytes) {
    int error = 0;
    std::unique_ptr<stb_vorbis, decltype(&stb_vorbis_close)> file(
        stb_vorbis_open_memory(reinterpret_cast<const unsigned char*>(bytes.data()), int(bytes.size()), &error, nullptr),
        stb_vorbis_close);
    if (!file) throw std::runtime_error("Vorbis data is damaged (" + std::to_string(error) + ")");
    const auto info = stb_vorbis_get_info(file.get());
    Clip clip{.channels = info.channels > 1 ? 2u : 1u, .rate = info.sample_rate};
    const size_t total = size_t(stb_vorbis_stream_length_in_samples(file.get())) * clip.channels;
    if (!total || total * 2 > MaxClipBytes) throw std::runtime_error("Vorbis length is out of range");
    clip.samples.resize(total);
    size_t at = 0;
    while (at < total) {
        const int n = stb_vorbis_get_samples_short_interleaved(file.get(), int(clip.channels), clip.samples.data() + at,
                                                               int(std::min(total - at, size_t(1) << 20)));
        if (n <= 0) break;
        at += size_t(n) * clip.channels;
    }
    clip.samples.resize(at);
    if (clip.samples.empty()) throw std::runtime_error("Vorbis has no samples");
    return clip;
}
} // namespace

Clip decodeClip(std::span<const std::byte> bytes) {
    if (bytes.size() > MaxClipBytes) throw std::runtime_error("Sound is too large to keep in memory");
    if (bytes.size() >= 12 && !std::memcmp(bytes.data(), "RIFF", 4) && !std::memcmp(bytes.data() + 8, "WAVE", 4))
        return decodeWav(bytes);
    if (bytes.size() >= 4 && !std::memcmp(bytes.data(), "OggS", 4)) return decodeVorbis(bytes);
    throw std::runtime_error("Not a WAV or Ogg Vorbis file");
}

Clip loadClip(const std::filesystem::path& file) {
    try {
        const auto bytes = readFile(file, MaxClipBytes);
        return decodeClip(std::as_bytes(std::span(bytes)));
    } catch (const std::exception& e) {
        throw std::runtime_error("Could not load sound " + pathText(file) + ": " + e.what());
    }
}

Clip mixdown(Clip clip) {
    if (clip.channels == 1) return clip;
    const size_t n = clip.frames();
    for (size_t i = 0; i < n; ++i)
        clip.samples[i] = int16_t((int(clip.samples[2 * i]) + clip.samples[2 * i + 1]) / 2);
    clip.samples.resize(n);
    clip.samples.shrink_to_fit();
    clip.channels = 1;
    return clip;
}

struct VorbisFile::Impl {
    std::unique_ptr<stb_vorbis, decltype(&stb_vorbis_close)> file{nullptr, stb_vorbis_close};
    uint32_t channels = 0, rate = 0;
    uint64_t frames = 0;
};

VorbisFile::VorbisFile(const std::filesystem::path& path) : impl_(std::make_unique<Impl>()) {
#if defined(_WIN32)
    std::FILE* handle = nullptr;
    _wfopen_s(&handle, path.c_str(), L"rb");
#else
    std::FILE* handle = std::fopen(path.c_str(), "rb");
#endif
    if (!handle) throw std::runtime_error("Could not open sound " + pathText(path));
    int error = 0;
    impl_->file.reset(stb_vorbis_open_file(handle, 1, &error, nullptr));
    // The decoder closes the handle itself, also when it fails.
    if (!impl_->file)
        throw std::runtime_error("Could not read sound " + pathText(path) + " (" + std::to_string(error) + ")");
    const auto info = stb_vorbis_get_info(impl_->file.get());
    impl_->channels = uint32_t(info.channels);
    impl_->rate = info.sample_rate;
    impl_->frames = stb_vorbis_stream_length_in_samples(impl_->file.get());
}

VorbisFile::~VorbisFile() = default;
VorbisFile::VorbisFile(VorbisFile&&) noexcept = default;
VorbisFile& VorbisFile::operator=(VorbisFile&&) noexcept = default;
uint32_t VorbisFile::channels() const { return impl_->channels; }
uint32_t VorbisFile::rate() const { return impl_->rate; }
uint64_t VorbisFile::frames() const { return impl_->frames; }

size_t VorbisFile::read(std::span<float> stereo) {
    size_t done = 0;
    while (done < stereo.size() / 2) {
        const int n = stb_vorbis_get_samples_float_interleaved(impl_->file.get(), 2, stereo.data() + done * 2,
                                                               int(std::min(stereo.size() - done * 2, size_t(1) << 16)));
        if (n <= 0) break;
        done += size_t(n);
    }
    if (impl_->channels == 1) // The decoder leaves the second channel empty.
        for (size_t i = 0; i < done; ++i) stereo[2 * i + 1] = stereo[2 * i];
    return done;
}

void VorbisFile::seek(uint64_t frame) {
    if (frame == 0) stb_vorbis_seek_start(impl_->file.get());
    else stb_vorbis_seek(impl_->file.get(), unsigned(std::min(frame, impl_->frames)));
}

} // namespace be::audio
