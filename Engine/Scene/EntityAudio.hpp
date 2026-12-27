#pragma once
#include "Scene/Entities.hpp"
#include "Audio/Mixer.hpp"

namespace be::scene {
// Reconcile placed voices with the scene after animation and physics.
// The mixer must outlive this adapter.
class SoundStage {
    struct Voice {
        audio::Sound id{};
        std::shared_ptr<const audio::Clip> clip;
        bool loop{};
        float gain{};
        bool live{};
    };
    std::map<Entity, Voice> voices_;
    audio::Mixer& mixer_;
public:
    explicit SoundStage(audio::Mixer& mixer) : mixer_(mixer) {}
    SoundStage(const SoundStage&) = delete;
    SoundStage& operator=(const SoundStage&) = delete;
    ~SoundStage();
    void update(Registry&);
    size_t size() const { return voices_.size(); }
};
} // namespace be::scene
