#include "Audio/AudioDevice.hpp"
#include <SDL3/SDL.h>

namespace be {
AudioDevice::AudioDevice() : initialized_(SDL_InitSubSystem(SDL_INIT_AUDIO)) {
    if (initialized_) id_ = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, nullptr);
}

AudioDevice::~AudioDevice() {
    if (id_) SDL_CloseAudioDevice(id_);
    if (initialized_) SDL_QuitSubSystem(SDL_INIT_AUDIO);
}
} // namespace be
