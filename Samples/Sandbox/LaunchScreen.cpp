#include "Platform/Paths.hpp"
#include "LaunchScreen.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace {

void blit(SDL_Surface* image, SDL_Surface* target, SDL_Rect rect) {
    if (!SDL_BlitSurfaceScaled(image, nullptr, target, &rect, SDL_SCALEMODE_LINEAR)) {
        throw std::runtime_error(std::string("Blit: ") + SDL_GetError());
    }
}

} // namespace

LaunchScreen::Image LaunchScreen::load(const char* filename) {
    const auto path = be::pathText(be::basePath() / "Assets" / filename);
    Image image(SDL_LoadPNG(path.c_str()), SDL_DestroySurface);
    if (!image) {
        throw std::runtime_error(path + ": " + SDL_GetError());
    }
    return image;
}

LaunchScreen::LaunchScreen()
    : station_(load("Station.png")), wordmark_(load("Wordmark.png")), controls_(load("Controls.png")) {
    SDL_SetSurfaceBlendMode(station_.get(), SDL_BLENDMODE_NONE);
}

void LaunchScreen::draw(SDL_Window* window) const {
    // SDL invalidates the previous window surface on resize.
    SDL_Surface* screen = SDL_GetWindowSurface(window);
    if (!screen) {
        throw std::runtime_error(std::string("Window surface: ") + SDL_GetError());
    }
    const int w = screen->w;
    const int h = screen->h;
    const auto black = SDL_MapSurfaceRGB(screen, 9, 14, 15);
    if (!SDL_FillSurfaceRect(screen, nullptr, black)) {
        throw std::runtime_error(SDL_GetError());
    }

    // Keep both the dark left margin and the explorer visible. Letterbox
    // unusually tall or wide windows instead of stretching the artwork.
    const double scale = std::min({w / 1152.0, h / 540.0, std::max(w / 1280.0, h / 720.0)});
    const auto px = [scale](int v) { return static_cast<int>(std::lround(v * scale)); };
    const int left = std::max(0, (w - px(1280)) / 2);
    const int top = (h - px(720)) / 2;
    const int bottom = std::min(h, top + px(720));
    blit(station_.get(), screen, {left, top, px(1280), px(720)});
    blit(wordmark_.get(), screen, {left + px(72), (h - px(112)) / 2, px(320), px(112)});
    const double ui = std::max(0.8, scale);
    const auto dp = [ui](int v) { return static_cast<int>(std::lround(v * ui)); };
    blit(controls_.get(), screen, {left + px(72), bottom - dp(76), dp(224), dp(28)});

    if (!SDL_UpdateWindowSurface(window)) {
        throw std::runtime_error(std::string("Present: ") + SDL_GetError());
    }
}
