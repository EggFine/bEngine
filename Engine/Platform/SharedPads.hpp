#pragma once
#include "Platform/Gamepad.hpp"
#include <algorithm>
#include <vector>

namespace be {
// One shared menu. Only the pad that claimed the current turn may send
// commands. Release at hand-off, or automatically if the owner disconnects.
class PadTurn {
    SDL_JoystickID owner_{};

  public:
    bool claim(SDL_JoystickID id) {
        if (!id || (owner_ && id != owner_)) return false;
        owner_ = id;
        return true;
    }
    void release() { owner_ = 0; }
    void lost(SDL_JoystickID id) {
        if (owner_ == id) release();
    }
    SDL_JoystickID owner() const { return owner_; }
};
class SharedPads final {
    struct Pad {
        SDL_JoystickID id;
        std::unique_ptr<SDL_Gamepad, decltype(&SDL_CloseGamepad)> handle;
        MenuStick stick;
    };
    std::vector<Pad> pads_;
    PadTurn turn_;
    bool initialized_;
    void add(SDL_JoystickID id) {
        if (std::ranges::find(pads_, id, &Pad::id) != pads_.end()) return;
        if (auto* handle = SDL_OpenGamepad(id)) pads_.push_back({id, {handle, SDL_CloseGamepad}, {}});
    }

  public:
    SharedPads() : initialized_(SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
        if (!initialized_) return;
        int count = 0;
        auto* ids = SDL_GetGamepads(&count);
        for (int i = 0; ids && i < count; ++i) add(ids[i]);
        SDL_free(ids);
    }
    ~SharedPads() {
        pads_.clear();
        if (initialized_) SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    }
    SharedPads(const SharedPads&) = delete;
    SharedPads& operator=(const SharedPads&) = delete;
    void handOff() { turn_.release(); }
    Navigation read(const SDL_Event& event) {
        if (!initialized_) return Navigation::None;
        switch (event.type) {
        case SDL_EVENT_GAMEPAD_ADDED: add(event.gdevice.which); break;
        case SDL_EVENT_GAMEPAD_REMOVED:
            turn_.lost(event.gdevice.which);
            std::erase_if(pads_, [&](const Pad& p) { return p.id == event.gdevice.which; });
            break;
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN: {
            const bool button = event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
            const auto id = button ? event.gbutton.which : event.gaxis.which;
            auto p = std::ranges::find(pads_, id, &Pad::id);
            if (p == pads_.end()) break;
            const auto nav =
                button ? menuButton(event.gbutton.button) : p->stick.latch(event.gaxis.axis, event.gaxis.value);
            if (nav != Navigation::None && turn_.claim(id)) return nav;
            break;
        }
        default: break;
        }
        return Navigation::None;
    }
};
} // namespace be
