#pragma once

#include <SDL3/SDL.h>
#include <array>

namespace be {
inline bool fullscreenShortcut(const SDL_KeyboardEvent& event) {
    return !event.repeat && (event.key == SDLK_F11 ||
           (event.key == SDLK_RETURN && (event.mod & SDL_KMOD_ALT)));
}
inline float wheelY(const SDL_MouseWheelEvent& event) {
    return event.direction == SDL_MOUSEWHEEL_FLIPPED ? -event.y : event.y;
}

// Keep presses released within one frame. Clear at frame end and on focus loss.
class KeyPresses {
    std::array<bool, SDL_SCANCODE_COUNT> tapped_{};
public:
    void press(const SDL_KeyboardEvent& key) {
        const auto index = size_t(key.scancode);
        if (index < tapped_.size()) tapped_[index] = true;
        if (key.mod & SDL_KMOD_SHIFT) tapped_[SDL_SCANCODE_LSHIFT] = true;
    }
    bool down(SDL_Scancode code, SDL_Window* owner) const {
        return tapped_[code] || (SDL_GetKeyboardFocus() == owner && SDL_GetKeyboardState(nullptr)[code]);
    }
    void clear() { tapped_.fill(false); }
};

// Hold or toggle an action such as crouch. In toggle mode each press flips the
// state until a press or another action releases it, for example jump to stand.
class ActionLatch {
    bool toggle_{}, on_{};
public:
    void mode(bool toggle) {
        if (toggle != toggle_) on_ = false;
        toggle_ = toggle;
    }
    void press() { if (toggle_) on_ = !on_; }
    void release() { on_ = false; }
    bool active(bool held) const { return toggle_ ? on_ : held; }
    bool engaged() const { return on_; }
};
} // namespace be
