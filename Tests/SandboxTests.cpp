#include "Controls.hpp"
#include "Platform/Window.hpp"
#include "Gyroscope.hpp"
#include "Hud.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

namespace {

void require(bool condition, const char* reason) {
    if (!condition) {
        throw std::runtime_error(reason);
    }
}

void pushKey(SDL_WindowID id, SDL_Keycode key, SDL_Keymod mod = SDL_KMOD_NONE, bool repeat = false) {
    SDL_Event event{};
    event.type = SDL_EVENT_KEY_DOWN;
    event.key.windowID = id;
    event.key.key = key;
    event.key.scancode = SDL_GetScancodeFromKey(key,nullptr);
    event.key.mod = mod;
    event.key.repeat = repeat;
    require(SDL_PushEvent(&event), "Could not enqueue key");
}

void testWindow() {
    be::VideoSystem video;
    be::Window window("bEngine tests", {800, 450});
    const SDL_WindowID id = SDL_GetWindowID(window.handle());
    require(id != 0, "No window ID");
    require(window.pixelSize() == be::Extent{800, 450}, "Unexpected initial size");
    require(!window.isFullscreen(), "Expected windowed startup");
    window.show();
    require(SDL_SetWindowSize(window.handle(), 960, 540), "Resize failed");
    require(sandbox::pollControls(window,true).redraw, "Resize did not request redraw");
    require(window.pixelSize() == be::Extent{960, 540}, "Pixel size did not change");

    pushKey(id, SDLK_F11);
    pushKey(id, SDLK_F11, SDL_KMOD_NONE, true);
    pushKey(id + 1, SDLK_ESCAPE);
    auto events = sandbox::pollControls(window,true);
    require(events.toggleFullscreen && !events.closeRequested, "Key repeat or window filtering failed");

    pushKey(id, SDLK_RETURN, SDL_KMOD_ALT);
    require(sandbox::pollControls(window,true).toggleFullscreen, "Alt+Enter ignored");
    pushKey(id, SDLK_W, SDL_KMOD_LSHIFT);
    SDL_Event release{};
    release.type = SDL_EVENT_KEY_UP;
    release.key.windowID = id;
    release.key.key = SDLK_W;
    release.key.scancode = SDL_SCANCODE_W;
    require(SDL_PushEvent(&release), "Could not enqueue release");
    pushKey(id, SDLK_F2);
    pushKey(id, SDLK_SPACE);
    pushKey(id, SDLK_F1);
    pushKey(id, SDLK_F3);
    pushKey(id, SDLK_F4);
    pushKey(id, SDLK_F7);
    pushKey(id, SDLK_EQUALS);
    pushKey(id, SDLK_R);
    SDL_Event drag{};
    drag.type = SDL_EVENT_MOUSE_MOTION;
    drag.motion.windowID = id;
    drag.motion.state = SDL_BUTTON_LMASK;
    drag.motion.xrel = 10;
    drag.motion.yrel = -3;
    SDL_Event scroll{};
    scroll.type = SDL_EVENT_MOUSE_WHEEL;
    scroll.wheel.windowID = id;
    scroll.wheel.direction = SDL_MOUSEWHEEL_FLIPPED;
    scroll.wheel.y = 2;
    require(SDL_PushEvent(&drag) && SDL_PushEvent(&scroll), "Mouse events not queued");
    events = sandbox::pollControls(window);
    require(events.pressedW && events.togglePause && events.toggleWireframe && events.toggleOverlay && events.resetView,
            "Sandbox shortcuts failed");
    require(events.dragX == 10 && events.dragY == -3 && events.wheel == -2, "Mouse controls failed");
    require(events.movement.forward == 1 && events.movement.fast, "Missed a short Shift+W press");
    require(events.cycleTime && events.animateSun && events.toggleMotion && events.exposureSteps == 1,
            "Lighting controls missing");
    require(sandbox::pollControls(window).movement.forward == 0, "Movement persisted after release");
    pushKey(id, SDLK_ESCAPE);
    require(sandbox::pollControls(window,true).closeRequested, "Esc ignored");

}

void testScene() {
    const auto mesh = Gyroscope::buildMesh();
    Gyroscope scene;
    const auto view = scene.view({1280,720},0,false);
    require(view.rotations.size() == mesh.parts.size(), "Missing transforms");
    size_t end = 0;
    for (const auto& part : mesh.parts) {
        require(part.firstIndex == end && part.indexCount && part.indexCount % 3 == 0, "Bad draw range");
        end += part.indexCount;
    }
    require(end == mesh.indices.size(), "Unused indices");
    for (const auto index : mesh.indices) require(index < mesh.vertices.size(), "Invalid index");
    for (const auto& v : mesh.vertices) {
        require(std::abs(glm::length(v.normal)-1.0f) < 0.0001f, "Invalid normal");
        require(std::isfinite(glm::length(v.position)), "Invalid coordinate");
    }

    const auto originalRing = view.rotations[2];
    scene.input({.dragX = 30, .wheel = 2});
    auto changed = scene.view({1280,720},0,false);
    require(changed.rotations[2] != originalRing && changed.viewProjection != view.viewProjection,
            "Drag and zoom did not update the scene");
    scene.input({.resetView = true});
    auto reset = scene.view({1280,720},0,false);
    require(reset.rotations[2] == originalRing && reset.viewProjection == view.viewProjection, "Reset failed");
    require(scene.view({1280,720},1,false).rotations[2] != originalRing, "Static scene");

    std::vector<be::Sprite> hud;
    for (be::Extent extent : {be::Extent{640,360}, {800,1200}, {3840,2160}}) {
        layoutHud(hud,extent,144,false,true);
        require(!hud.empty(), "HUD missing");
        for (const auto& sprite : hud) {
            for (auto rect : {sprite.rect,sprite.uv}) {
                require(rect.x >= 0 && rect.y >= 0 && rect.z > 0 && rect.w > 0 &&
                        rect.x + rect.z <= 1 && rect.y + rect.w <= 1, "HUD outside bounds");
            }
        }
    }
}

} // namespace

int main(int, char**) {
    try {
        testScene();
        testWindow();
        require(SDL_WasInit(SDL_INIT_VIDEO) == 0, "Video subsystem leaked");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
