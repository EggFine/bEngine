#pragma once
#include "Assets/AssetManager.hpp"
#include "Audio/Clip.hpp"
#include <span>

namespace be::assets {
inline void registerAudio(AssetManager& manager) {
    manager.loader<audio::Clip>([](const AssetSource& src) {
        const auto bytes = src.read();
        auto clip = audio::decodeClip(std::as_bytes(std::span(bytes)));
        const size_t size = sizeof(clip) + clip.samples.capacity() * sizeof(int16_t);
        return Decoded<audio::Clip>{std::move(clip), size};
    });
}
} // namespace be::assets
