#include "Audio/MixerState.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

// The owner's side of the mixer: it only writes commands and reads files.
namespace be::audio {
namespace {
bool sane(const Play& p) {
    const auto finite = [](Vec3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); };
    return std::isfinite(p.gain) && std::isfinite(p.pitch) && p.pitch > 0 && finite(p.position) && finite(p.velocity);
}
} // namespace

Mixer::Mixer() : impl_(std::make_unique<Impl>()) {
    impl_->spaces[0].in = impl_->spaces[0].out = impl_->spaces[0].inTarget = impl_->spaces[0].outTarget = 1;
}
Mixer::~Mixer() = default;

Sound Mixer::Impl::send(Command c) {
    if (queue.push(c)) return c.id;
    refused.fetch_add(1, std::memory_order_relaxed);
    return 0;
}

Sound Mixer::play(const Play& p) {
    if (!sane(p) || (!p.source && (!p.clip || p.clip->samples.empty()))) return 0;
    if (p.placed && !p.source && p.clip->channels != 1) throw std::invalid_argument("Only mono clips can be placed in the world");
    Command c{.kind = Command::Kind::Play, .id = impl_->last + 1, .play = p};
    if (p.source) c.play.clip = nullptr, c.play.placed = false;
    const Sound id = impl_->send(c);
    if (id) impl_->last = id;
    return id;
}

Sound Mixer::play(Clip&& made, Play how) {
    how.clip = &made;
    how.source = nullptr;
    if (made.samples.empty() || !sane(how)) return 0;
    if (how.placed && made.channels != 1) throw std::invalid_argument("Only mono clips can be placed in the world");
    for (int i = 0; i < MaxMade; ++i) {
        auto& slot = impl_->clips[size_t(i)];
        if (slot.busy.load(std::memory_order_acquire)) continue;
        slot.clip = std::move(made);
        slot.busy.store(true, std::memory_order_relaxed);
        how.clip = &slot.clip;
        const Sound id = impl_->send({.kind = Command::Kind::Play, .id = impl_->last + 1, .made = i, .play = how});
        if (id) impl_->last = id;
        else slot.busy.store(false, std::memory_order_relaxed);
        return id;
    }
    impl_->refused.fetch_add(1, std::memory_order_relaxed);
    return 0;
}

Sound Mixer::stream(const std::filesystem::path& path, const Play& how) {
    if (!sane(how)) return 0;
    VorbisFile file(path);
    const std::lock_guard lock(impl_->files);
    for (int i = 0; i < MaxStreams; ++i) {
        auto& slot = impl_->slots[size_t(i)];
        if (slot.state.load(std::memory_order_acquire) != FileSlot::Free) continue;
        slot.step = float(file.rate()) / Rate;
        slot.file = std::move(file);
        slot.loop = how.loop;
        slot.written = 0;
        slot.taken = 0;
        slot.ended = false;
        slot.fill(4096); // Enough to begin at once. The helper reads the rest.
        slot.state.store(FileSlot::Active, std::memory_order_release);
        Command c{.kind = Command::Kind::Play, .id = impl_->last + 1, .slot = i, .play = how};
        c.play.clip = nullptr;
        c.play.source = nullptr;
        c.play.placed = false;
        const Sound id = impl_->send(c);
        if (id) impl_->last = id;
        else slot.state.store(FileSlot::Done, std::memory_order_release);
        return id;
    }
    impl_->refused.fetch_add(1, std::memory_order_relaxed);
    return 0;
}

void FileSlot::fill(size_t most) {
    std::array<float, 2048> piece;
    while (most > 0 && !ended.load(std::memory_order_relaxed)) {
        const size_t to = written.load(std::memory_order_relaxed);
        const size_t room = Ring - (to - taken.load(std::memory_order_acquire));
        const size_t want = std::min({room, most, piece.size() / 2});
        if (want == 0) return;
        const size_t got = file->read({piece.data(), want * 2});
        for (size_t i = 0; i < got; ++i) {
            ring[(to + i) % Ring * 2] = piece[2 * i];
            ring[(to + i) % Ring * 2 + 1] = piece[2 * i + 1];
        }
        written.store(to + got, std::memory_order_release);
        most -= got;
        if (got < want) {
            // A file with nothing in it would otherwise loop for ever.
            if (loop && file->frames() > 0) file->seek(0);
            else ended.store(true, std::memory_order_release);
        }
    }
}

void Mixer::feed() {
    const std::lock_guard lock(impl_->files);
    for (auto& slot : impl_->slots) {
        const int state = slot.state.load(std::memory_order_acquire);
        if (state == FileSlot::Active) {
            slot.fill(FileSlot::Ring);
        } else if (state == FileSlot::Done) {
            slot.file.reset();
            slot.state.store(FileSlot::Free, std::memory_order_release);
        }
    }
}

void Mixer::stop(Sound id, float fade) {
    if (id) impl_->send({.kind = Command::Kind::Stop, .id = id, .a = fade});
}
void Mixer::stopAll(float fade) { impl_->send({.kind = Command::Kind::StopAll, .a = fade}); }
void Mixer::move(Sound id, Vec3 position, Vec3 velocity) {
    Command c{.kind = Command::Kind::Move, .id = id};
    c.play.position = position;
    c.play.velocity = velocity;
    if (id && sane(c.play)) impl_->send(c);
}
void Mixer::occlude(Sound id, float amount) {
    if (id) impl_->send({.kind = Command::Kind::Occlude, .id = id, .a = std::clamp(amount, 0.f, 1.f)});
}
void Mixer::tune(Sound id, float gain, float pitch) {
    if (id && std::isfinite(gain) && pitch > 0) impl_->send({.kind = Command::Kind::Tune, .id = id, .a = gain, .b = pitch});
}

bool Mixer::playing(Sound id) const {
    if (!id) return false;
    // Still in the queue, or in the table the callback publishes.
    if (id > impl_->started.load(std::memory_order_acquire)) return id <= impl_->last;
    return std::ranges::any_of(impl_->live, [id](const auto& l) { return l.load(std::memory_order_relaxed) == id; });
}

void Mixer::listener(const Listener& l) { impl_->send({.kind = Command::Kind::Listener, .listener = l}); }
void Mixer::surroundings(const Surroundings& s) {
    for (int i = 0; i < int(impl_->places.size()); ++i) {
        auto& slot = impl_->places[size_t(i)];
        if (slot.busy.load(std::memory_order_acquire)) continue;
        slot.what = s;
        slot.what.count = std::clamp(s.count, 0, Surroundings::Most);
        slot.tail = tail(slot.what);
        slot.busy.store(true, std::memory_order_relaxed);
        impl_->tail = slot.tail;
        if (!impl_->send({.kind = Command::Kind::Surroundings, .id = 1, .slot = i})) slot.busy.store(false, std::memory_order_relaxed);
        return;
    }
    // Nobody renders. The next call says the same again.
}
void Mixer::master(float gain) { impl_->send({.kind = Command::Kind::Master, .a = std::clamp(gain, 0.f, 4.f)}); }
void Mixer::volume(Bus bus, float gain) {
    impl_->send({.kind = Command::Kind::Volume, .slot = int(bus), .a = std::clamp(gain, 0.f, 4.f)});
}
void Mixer::mono(bool on) { impl_->send({.kind = Command::Kind::Mono, .a = on ? 1.f : 0.f}); }

MixerStats Mixer::stats() {
    return {.tail = impl_->tail, .playing = impl_->playing, .heard = impl_->heard, .refused = impl_->refused, .starved = impl_->starved,
            .peak = impl_->peak.exchange(0), .duck = impl_->duckLevel};
}

} // namespace be::audio
