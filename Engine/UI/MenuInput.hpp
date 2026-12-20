#pragma once
#include "Platform/Gamepad.hpp"
#include "Platform/Input.hpp"
#include "Renderer/Renderer2D.hpp"

namespace be::ui {

enum class Device { Mouse, Keyboard, Pad };
struct MenuEvent {
    enum Kind { Ignore, Key, Button, Stick, Pointer, Release, Wheel, Focus, Disconnected } kind{};
    Device device = Device::Keyboard;
    Navigation direction = Navigation::None;
    Point2D position{};
    SDL_Keycode key{};
    Uint8 button{};
    int wheel{};
    bool pressed{}, held{}, focused{}, fullscreen{}, repeat{};
};

// A single event adapter can serve both a host menu and an embedded VN.
// The host still owns the SDL event loop and window lifecycle.
class MenuInput {
    Gamepad pad_;
    MenuStick stick_;
    bool focused_ = true;
public:
    MenuEvent translate(Renderer2D& renderer, const SDL_Event& e) {
        MenuEvent out;
        switch (e.type) {
        case SDL_EVENT_WINDOW_FOCUS_LOST:
        case SDL_EVENT_WINDOW_FOCUS_GAINED:
            focused_ = e.type == SDL_EVENT_WINDOW_FOCUS_GAINED;
            stick_.reset();
            out.kind = MenuEvent::Focus;
            out.focused = focused_;
            break;
        case SDL_EVENT_KEY_DOWN:
            if (!focused_) break;
            out.direction = menuKey(e.key.key);
            out.repeat = e.key.repeat;
            if (out.repeat && (out.direction == Navigation::Confirm || out.direction == Navigation::Back)) return {};
            out.kind = MenuEvent::Key;
            out.key = e.key.key;
            out.fullscreen = fullscreenShortcut(e.key);
            break;
        case SDL_EVENT_MOUSE_MOTION:
            if (!focused_) break;
            out.kind = MenuEvent::Pointer;
            out.device = Device::Mouse;
            out.position = renderer.fromWindow(e.motion.x, e.motion.y);
            out.held = (e.motion.state & SDL_BUTTON_LMASK) != 0;
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            if (!focused_) break;
            out.device = Device::Mouse;
            if (e.button.button == SDL_BUTTON_RIGHT) {
                out.kind = MenuEvent::Button;
                out.direction = Navigation::Back;
            } else if (e.button.button == SDL_BUTTON_LEFT && e.button.clicks <= 1) {
                out.kind = MenuEvent::Pointer;
                out.position = renderer.fromWindow(e.button.x, e.button.y);
                out.pressed = true;
            }
            break;
        case SDL_EVENT_MOUSE_BUTTON_UP: out.kind = MenuEvent::Release; break;
        case SDL_EVENT_MOUSE_WHEEL:
            if (!focused_ || !e.wheel.y) break;
            out.kind = MenuEvent::Wheel;
            out.device = Device::Mouse;
            out.wheel = wheelY(e.wheel) > 0 ? 1 : -1;
            break;
        case SDL_EVENT_GAMEPAD_ADDED:
        case SDL_EVENT_GAMEPAD_REMOVED:
            if (pad_.handleDevice(e)) {
                stick_.reset();
                if (e.type == SDL_EVENT_GAMEPAD_REMOVED) out.kind = MenuEvent::Disconnected;
            }
            break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            if (!focused_ || !pad_.accepts(e.gbutton.which)) break;
            out.kind = MenuEvent::Button;
            out.device = Device::Pad;
            out.button = e.gbutton.button;
            out.direction = menuButton(out.button);
            if (out.button == SDL_GAMEPAD_BUTTON_START) out.direction = Navigation::Confirm;
            break;
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
            if (!focused_ || !pad_.accepts(e.gaxis.which)) break;
            out.direction = stick_.latch(e.gaxis.axis, e.gaxis.value);
            if (out.direction == Navigation::None) break;
            out.kind = MenuEvent::Stick;
            out.device = Device::Pad;
            break;
        }
        return out;
    }
};
} // namespace be::ui
