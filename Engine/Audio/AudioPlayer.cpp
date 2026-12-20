#include "Audio/AudioDevice.hpp"
#include "Audio/AudioPlayer.hpp"
#include "Core/File.hpp"

#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <climits>
#include <string>

namespace be {
namespace {
struct Track {
    std::unique_ptr<Uint8, decltype(&SDL_free)> bytes{nullptr, SDL_free};
    Uint32 length{}, cursor{};
    // Destroy the stream before releasing its callback data.
    std::unique_ptr<SDL_AudioStream, decltype(&SDL_DestroyAudioStream)> stream{nullptr, SDL_DestroyAudioStream};

    static void SDLCALL repeat(void* userdata, SDL_AudioStream* audio, int needed, int) {
        auto& t = *static_cast<Track*>(userdata);
        while (needed > 0) {
            const auto n = std::min(Uint32(needed), t.length - t.cursor);
            if (!SDL_PutAudioStreamData(audio, t.bytes.get() + t.cursor, int(n))) break;
            t.cursor = (t.cursor + n) % t.length;
            needed -= int(n);
        }
    }
};
} // namespace

struct AudioPlayer::Impl {
    AudioDevice device; // Outlives the bound streams below.
    std::array<std::unique_ptr<Track>, 3> tracks;
    std::array<float, 3> gain{1, 1, 1};
};

AudioPlayer::AudioPlayer() : impl_(std::make_unique<Impl>()) {}
AudioPlayer::~AudioPlayer() = default;

bool AudioPlayer::available() const { return impl_->device.id() != 0; }

bool AudioPlayer::play(Channel channel, const std::filesystem::path& path, bool loop) {
    if (!available()) return false;
    const auto name = pathText(path);
    auto track = std::make_unique<Track>();
    SDL_AudioSpec spec{};
    Uint8* data{};
    if (!SDL_LoadWAV(name.c_str(), &spec, &data, &track->length)) return false;
    track->bytes.reset(data);
    if (!track->length || track->length > INT_MAX) return false;
    track->stream.reset(SDL_CreateAudioStream(&spec, &spec));
    auto* stream = track->stream.get();
    const size_t slot = size_t(channel);
    if (!stream || !SDL_SetAudioStreamGain(stream, impl_->gain.at(slot))) return false;
    if (loop) {
        if (!SDL_SetAudioStreamGetCallback(stream, Track::repeat, track.get())) return false;
    } else {
        if (!SDL_PutAudioStreamData(stream, data, int(track->length)) || !SDL_FlushAudioStream(stream)) return false;
        track->bytes.reset();
    }
    if (!SDL_BindAudioStream(impl_->device.id(), stream)) return false;
    impl_->tracks.at(slot) = std::move(track);
    return true;
}

bool AudioPlayer::playing(Channel channel) const {
    const auto& t = impl_->tracks.at(size_t(channel));
    return t && (t->bytes || SDL_GetAudioStreamAvailable(t->stream.get()) > 0);
}

void AudioPlayer::stop(Channel channel) { impl_->tracks.at(size_t(channel)).reset(); }

void AudioPlayer::volume(Channel channel, float gain) {
    auto& value = impl_->gain.at(size_t(channel));
    value = std::clamp(gain, 0.f, 1.f);
    if (auto& t = impl_->tracks.at(size_t(channel))) SDL_SetAudioStreamGain(t->stream.get(), value);
}

void AudioPlayer::mute(bool silent) {
    if (available()) SDL_SetAudioDeviceGain(impl_->device.id(), silent ? 0.f : 1.f);
}
} // namespace be
