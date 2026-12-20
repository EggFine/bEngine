#pragma once

#include <SDL3/SDL.h>
#include <memory>

namespace be {
// Owns a single active device. Other controllers never drive the same menu.
class Gamepad final {
    bool initialized_{};
    std::unique_ptr<SDL_Gamepad, decltype(&SDL_CloseGamepad)> pad_{nullptr, SDL_CloseGamepad};
    void connect(SDL_JoystickID exclude = 0);
public:
    explicit Gamepad(bool enable = true);
    ~Gamepad();
    SDL_Gamepad* get() const { return pad_.get(); }
    explicit operator bool() const { return bool(pad_); }
    bool accepts(SDL_JoystickID id) const;
    bool handleDevice(const SDL_Event&); // true if selection changed
    float axis(SDL_GamepadAxis, float deadzone = 0) const;
    bool held(SDL_GamepadButton) const;
};

enum class Navigation { None, Up, Down, Left, Right, Confirm, Back };
Navigation menuButton(Uint8 button);
Navigation menuKey(SDL_Keycode key);

struct StickRepeat {
    float threshold = .57f;
    float delay = .39f;
    float interval = .148f;
};

class MenuStick {
    Navigation last_ = Navigation::None;
    float remaining_{};
    int axis_ = -1;
public:
    void reset() { *this = {}; }
    // Frame-driven navigation for menus with hold-to-repeat.
    Navigation poll(float x, float y, float dt, StickRepeat repeat = {});
    // Event-driven navigation requiring a return to center.
    Navigation latch(Uint8 axis, int value, int threshold = 22000, int release = 11000);
};
} // namespace be
