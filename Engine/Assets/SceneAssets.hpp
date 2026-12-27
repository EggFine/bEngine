#pragma once
#include "Assets/AssetManager.hpp"
#include "Scene/StaticScene.hpp"

namespace be::assets {
// Full material scenes (including external buffers/images) and standalone
// sRGB PNG/JPEG textures. Uses the same importer as loadGltf.
void registerScenes(AssetManager&);
} // namespace be::assets
