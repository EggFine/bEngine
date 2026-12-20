#pragma once

#include "Scene/Mesh.hpp"
#include "Renderer/SceneView.hpp"

namespace be {

uint8_t chooseLod(const DrawRange& part, const SceneView& view, int outputHeight,
                  uint8_t previousLevel);

} // namespace be
