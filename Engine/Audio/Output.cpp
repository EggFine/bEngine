#include "Audio/Output.hpp"
#include "Audio/AudioDevice.hpp"

#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace be::audio {

struct Output::Impl {
    AudioDevice device;
    std::unique_ptr<SDL_AudioStream, decltype(&SDL_DestroyAudioStream)> stream{nullptr, SDL_DestroyAudioStream};
    std::jthread reader;

    static void SDLCALL fill(void* mixer, SDL_AudioStream* target, int needed, int) {
        std::array<float, 512> piece;
        constexpr int Frame = 2 * sizeof(float);
        for (int left = (needed + Frame - 1) / Frame; left > 0;) {
            const int n = std::min(left, int(piece.size() / 2));
            static_cast<Mixer*>(mixer)->render(piece.data(), n);
            if (!SDL_PutAudioStreamData(target, piece.data(), n * Frame)) return;
            left -= n;
        }
    }
};

Output::Output(Mixer& mixer) : impl_(std::make_unique<Impl>()) {
    auto& m = *impl_;
    if (!m.device.available()) return;
    const SDL_AudioSpec format{SDL_AUDIO_F32, 2, Mixer::Rate};
    m.stream.reset(SDL_CreateAudioStream(&format, &format));
    if (!m.stream || !SDL_SetAudioStreamGetCallback(m.stream.get(), Impl::fill, &mixer) ||
        !SDL_BindAudioStream(m.device.id(), m.stream.get())) {
        m.stream.reset();
        return;
    }
    m.reader = std::jthread([&mixer](std::stop_token stop) {
        std::mutex idle;
        std::condition_variable_any wake;
        while (!stop.stop_requested()) {
            mixer.feed();
            std::unique_lock lock(idle);
            wake.wait_for(lock, stop, std::chrono::milliseconds(50), [] { return false; });
        }
    });
}

// The reader stops first, then the stream, which waits for a running callback.
Output::~Output() = default;
bool Output::available() const { return impl_->stream != nullptr; }

} // namespace be::audio
