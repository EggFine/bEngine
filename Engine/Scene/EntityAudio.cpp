#include "Scene/EntityAudio.hpp"

namespace be::scene {
SoundStage::~SoundStage() {
    for (auto& [entity, voice] : voices_) mixer_.stop(voice.id);
}
void SoundStage::update(Registry& scene) {
    for (auto& [e, voice] : voices_) voice.live = false;
    scene.each<AudioSource>([&](Entity e, AudioSource& source) {
        auto clip = source.clip.snapshot();
        if (!clip) return;
        auto& voice = voices_[e];
        const glm::vec3 p(scene.worldMatrix(e)[3]);
        if (voice.clip != clip || voice.loop != source.loop) {
            if (voice.id) mixer_.stop(voice.id);
            audio::Play how;
            how.placed = true;
            how.position = {p.x, p.y, p.z};
            how.loop = source.loop;
            how.gain = source.gain;
            // The mixer owns this copy until playback (including fade) ends.
            auto id = mixer_.play(clip->channels == 1 ? audio::Clip(*clip) : audio::mixdown(*clip), how);
            voice = {id, std::move(clip), how.loop, how.gain, true};
        } else {
            mixer_.move(voice.id, {p.x, p.y, p.z});
            if (voice.gain != source.gain) mixer_.tune(voice.id, voice.gain = source.gain);
            voice.live = true;
        }
    });
    std::erase_if(voices_, [&](const auto& item) {
        if (item.second.live) return false;
        mixer_.stop(item.second.id);
        return true;
    });
}
} // namespace be::scene
