#include "Audio/Output.hpp"
#include "Audio/AudioDevice.hpp"

#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace be::audio {

struct Output::Impl {
    using Clock = std::chrono::steady_clock;
    Mixer& mixer;
    explicit Impl(Mixer& m) : mixer(m) {}
    // Written by the callback, taken by `load`.
    std::atomic<int64_t> busy{}, frames{}; // Nanoseconds, frames.
    std::atomic<float> busiest{};
    std::atomic<int> late{};
    Clock::time_point due{}; // When the samples given out so far end. The callback's own.
    AudioDevice device;
    std::unique_ptr<SDL_AudioStream, decltype(&SDL_DestroyAudioStream)> stream{nullptr, SDL_DestroyAudioStream};
    std::jthread reader;

    static void SDLCALL fill(void* self, SDL_AudioStream* target, int needed, int) {
        auto& m = *static_cast<Impl*>(self);
        if (needed <= 0) return;
        std::array<float, 512> piece;
        const auto start = Clock::now();
        constexpr int Frame = 2 * sizeof(float);
        for (int left = (needed + Frame - 1) / Frame; left > 0;) {
            const int n = std::min(left, int(piece.size() / 2));
            m.mixer.render(piece.data(), n);
            if (!SDL_PutAudioStreamData(target, piece.data(), n * Frame)) return;
            left -= n;
        }
        const auto end = Clock::now();
        const int count = needed / Frame;
        const auto length = std::chrono::nanoseconds(int64_t(count) * 1000000000 / Mixer::Rate);
        const float share = std::chrono::duration<float>(end - start) / std::chrono::duration<float>(length);
        m.busy.fetch_add(std::chrono::nanoseconds(end - start).count(), std::memory_order_relaxed);
        m.frames.fetch_add(count, std::memory_order_relaxed);
        if (share > m.busiest.load(std::memory_order_relaxed)) m.busiest.store(share, std::memory_order_relaxed);
        // The device holds about one more buffer than it asks for. Coming a
        // whole buffer after the last samples ran out leaves a hole.
        const bool hole = m.due != Clock::time_point{} && start > m.due + 2 * length + std::chrono::milliseconds(5);
        if (share > 1 || hole) m.late.fetch_add(1, std::memory_order_relaxed);
        m.due = std::max(start, hole ? start : m.due) + length;
    }
};

Output::Output(Mixer& mixer) : impl_(std::make_unique<Impl>(mixer)) {
    auto& m = *impl_;
    if (!m.device.available()) return;
    const SDL_AudioSpec format{SDL_AUDIO_F32, 2, Mixer::Rate};
    m.stream.reset(SDL_CreateAudioStream(&format, &format));
    if (!m.stream || !SDL_SetAudioStreamGetCallback(m.stream.get(), Impl::fill, &m) ||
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
OutputLoad Output::load() {
    auto& m = *impl_;
    const float seconds = float(m.frames.exchange(0)) / Mixer::Rate;
    return {.share = seconds > 0 ? float(m.busy.exchange(0)) * 1e-9f / seconds : 0.f,
            .busiest = m.busiest.exchange(0), .late = m.late.exchange(0), .seconds = seconds};
}

} // namespace be::audio
