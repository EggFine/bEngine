#pragma once
#include "Platform/Window.hpp"
#include "Renderer/FreeCamera.hpp"

namespace sandbox {
struct Controls : be::WindowEvents, be::CameraInput {
    bool togglePause{}, toggleWireframe{}, pressedW{}, toggleOverlay{};
    bool cycleTime{}, animateSun{}, toggleMotion{};
    int exposureSteps{};
    be::Movement movement{};
};
Controls pollControls(const be::Window&, bool wait = false);
} // namespace sandbox
