#include "Controls.hpp"
#include "Platform/Input.hpp"

namespace sandbox {
Controls pollControls(const be::Window& window, bool wait) {
    Controls out;
    be::KeyPresses keys;
    SDL_Event e{};
    while (window.pollEvent(e, wait)) {
        wait = false;
        out.process(e);
        switch (e.type) {
        case SDL_EVENT_KEY_DOWN:
            if (e.key.repeat) break;
            keys.press(e.key);
            switch (e.key.key) {
            case SDLK_ESCAPE: out.closeRequested = true; break;
            case SDLK_SPACE: out.togglePause = !out.togglePause; break;
            case SDLK_W: out.pressedW = !out.pressedW; break;
            case SDLK_F1: out.toggleOverlay = !out.toggleOverlay; break;
            case SDLK_F2: out.toggleWireframe = !out.toggleWireframe; break;
            case SDLK_F3: out.cycleTime = true; break;
            case SDLK_F4: out.animateSun = true; break;
            case SDLK_F7: out.toggleMotion = !out.toggleMotion; break;
            case SDLK_EQUALS: case SDLK_KP_PLUS: ++out.exposureSteps; break;
            case SDLK_MINUS: case SDLK_KP_MINUS: --out.exposureSteps; break;
            case SDLK_R: out.resetView = true; break;
            default: break;
            }
            break;
        case SDL_EVENT_WINDOW_FOCUS_LOST: keys.clear(); break;
        case SDL_EVENT_MOUSE_MOTION:
            if (e.motion.state & (SDL_BUTTON_LMASK | SDL_BUTTON_RMASK)) {
                out.dragX += e.motion.xrel;
                out.dragY += e.motion.yrel;
            }
            break;
        case SDL_EVENT_MOUSE_WHEEL: out.wheel += be::wheelY(e.wheel); break;
        default: break;
        }
    }
    const auto down = [&](SDL_Scancode k) { return keys.down(k, window.handle()); };
    const auto axis = [&](SDL_Scancode pos, SDL_Scancode neg) { return float(down(pos))-float(down(neg)); };
    out.movement = {axis(SDL_SCANCODE_D, SDL_SCANCODE_A), axis(SDL_SCANCODE_E, SDL_SCANCODE_Q),
                    axis(SDL_SCANCODE_W, SDL_SCANCODE_S), down(SDL_SCANCODE_LSHIFT) || down(SDL_SCANCODE_RSHIFT)};
    return out;
}
} // namespace sandbox
