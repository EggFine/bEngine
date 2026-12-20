#pragma once

#include <SDL3/SDL.h>
#include <memory>

// P0 only. Keep the software presentation path separate from the engine.
class LaunchScreen final {
public:
    LaunchScreen();
    void draw(SDL_Window* window) const;

private:
    using Image = std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)>;
    static Image load(const char* filename);
    Image station_;
    Image wordmark_;
    Image controls_;
};
