#include "Platform/Analog.hpp"
#include "Platform/Gamepad.hpp"
#include <algorithm>
#include <cmath>

namespace be {
Gamepad::Gamepad(bool enable) : initialized_(enable && SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
    if (initialized_) connect();
}
Gamepad::~Gamepad() {
    pad_.reset();
    if (initialized_) SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
}
void Gamepad::connect(SDL_JoystickID exclude) {
    int count = 0;
    auto* ids = SDL_GetGamepads(&count);
    for (int n = 0; ids && n < count && !pad_; ++n)
        if (ids[n] != exclude) pad_.reset(SDL_OpenGamepad(ids[n]));
    SDL_free(ids);
}
bool Gamepad::accepts(SDL_JoystickID id) const {
    return pad_ && SDL_GetGamepadID(get()) == id;
}
bool Gamepad::handleDevice(const SDL_Event& e) {
    if (!initialized_) return false;
    if (e.type == SDL_EVENT_GAMEPAD_ADDED && !pad_) {
        pad_.reset(SDL_OpenGamepad(e.gdevice.which));
        return bool(pad_);
    }
    if (e.type == SDL_EVENT_GAMEPAD_REMOVED && accepts(e.gdevice.which)) {
        pad_.reset();
        connect(e.gdevice.which);
        return true;
    }
    return false;
}
float Gamepad::axis(SDL_GamepadAxis a, float deadzone) const {
    if (!pad_) return 0;
    const float value = SDL_GetGamepadAxis(get(), a) / 32768.f;
    return axisResponse(value, deadzone);
}
bool Gamepad::held(SDL_GamepadButton button) const {
    return pad_ && SDL_GetGamepadButton(get(), button);
}

Navigation menuButton(Uint8 button) {
    using enum Navigation;
    switch (button) {
    case SDL_GAMEPAD_BUTTON_SOUTH: return Confirm;
    case SDL_GAMEPAD_BUTTON_EAST: return Back;
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return Up;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return Down;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return Left;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return Right;
    default: return None;
    }
}
Navigation menuKey(SDL_Keycode key) {
    using enum Navigation;
    switch (key) {
    case SDLK_UP: case SDLK_W: return Up;
    case SDLK_DOWN: case SDLK_S: return Down;
    case SDLK_LEFT: case SDLK_A: return Left;
    case SDLK_RIGHT: case SDLK_D: return Right;
    case SDLK_RETURN: case SDLK_KP_ENTER: case SDLK_SPACE: return Confirm;
    case SDLK_ESCAPE: return Back;
    default: return None;
    }
}
Navigation MenuStick::poll(float x, float y, float dt, StickRepeat repeat) {
    using enum Navigation;
    const bool vertical = std::abs(y) > std::abs(x);
    const auto active = std::max(std::abs(x), std::abs(y)) >= repeat.threshold;
    const auto direction = !active ? None : vertical ? (y > 0 ? Down : Up) : (x > 0 ? Right : Left);
    remaining_ -= dt;
    if (direction == last_ && remaining_ > 0) return None;
    remaining_ = direction == last_ ? repeat.interval : repeat.delay;
    last_ = direction;
    return direction;
}
Navigation MenuStick::latch(Uint8 axis, int value, int threshold, int release) {
    using enum Navigation;
    if (axis != SDL_GAMEPAD_AXIS_LEFTX && axis != SDL_GAMEPAD_AXIS_LEFTY) return None;
    if (axis_ == axis && std::abs(value) < release) axis_ = -1;
    if (axis_ != -1 || std::abs(value) <= threshold) return None;
    axis_ = axis;
    if (axis == SDL_GAMEPAD_AXIS_LEFTY) return value < 0 ? Up : Down;
    return value < 0 ? Left : Right;
}
} // namespace be
