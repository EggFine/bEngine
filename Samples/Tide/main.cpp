#include "Platform/Gamepad.hpp"
#include "Platform/Input.hpp"
#include "Platform/Paths.hpp"
#include "Game.hpp"
#include "Core/Log.hpp"

#include <SDL3/SDL_main.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <stdexcept>

namespace {
using namespace tide;

be::Extent initialSize() {
    SDL_Rect bounds{};
    if (!SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &bounds)) return canvas;
    const int scale = std::clamp(std::min((bounds.w - 40) / 16, (bounds.h - 90) / 9), 40, 80);
    return {16 * scale, 9 * scale};
}

void button(Game& game, Uint8 action) {
    switch (action) {
    case SDL_GAMEPAD_BUTTON_SOUTH: game.key(SDLK_RETURN); break;
    case SDL_GAMEPAD_BUTTON_EAST: game.back(); break;
    case SDL_GAMEPAD_BUTTON_NORTH: game.key(SDLK_H); break;
    case SDL_GAMEPAD_BUTTON_WEST: game.key(SDLK_A); break;
    case SDL_GAMEPAD_BUTTON_DPAD_UP: game.key(SDLK_UP); break;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: game.key(SDLK_DOWN); break;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: game.key(SDLK_F5); break;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: game.key(SDLK_F9); break;
    default: break;
    }
}

void run(Game& game, be::Window& window, be::Renderer2D& renderer) {
    using Clock = std::chrono::steady_clock;
    be::Gamepad pad;
    window.show();
    auto previous = Clock::now();
    while (!game.quit()) {
        const auto start = Clock::now();
        SDL_Event event;
        while (window.pollEvent(event)) {
            switch (event.type) {
            case SDL_EVENT_QUIT:
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED: return;
            case SDL_EVENT_KEY_DOWN:
                if (!event.key.repeat) {
                    const auto key = event.key.key;
                    if (key == SDLK_RETURN && (event.key.mod & SDL_KMOD_ALT)) window.toggleFullscreen();
                    else game.key(key);
                }
                break;
            case SDL_EVENT_MOUSE_MOTION:
                game.pointer(renderer.fromWindow(event.motion.x, event.motion.y), false);
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                if (event.button.button == SDL_BUTTON_LEFT)
                    game.pointer(renderer.fromWindow(event.button.x, event.button.y), true);
                if (event.button.button == SDL_BUTTON_RIGHT) game.back();
                break;
            case SDL_EVENT_MOUSE_WHEEL:
                if (event.wheel.y != 0)
                    game.wheel(be::wheelY(event.wheel) > 0 ? 1 : -1);
                break;
            case SDL_EVENT_GAMEPAD_ADDED:
            case SDL_EVENT_GAMEPAD_REMOVED: pad.handleDevice(event); break;
            case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
                if (pad.accepts(event.gbutton.which)) button(game, event.gbutton.button);
                break;
            default: break;
            }
        }
        if (game.toggleFullscreen) {
            window.toggleFullscreen();
            game.toggleFullscreen = false;
        }
        if (window.isMinimized()) {
            SDL_Delay(100);
            previous = Clock::now();
            continue;
        }
        game.tick(std::min(.1f, std::chrono::duration<float>(start - previous).count()));
        previous = start;
        game.draw();
        renderer.present();
        const auto cost = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
        if (cost < 16666667) SDL_DelayNS(Uint64(16666667 - cost));
    }
}
} // namespace

int main(int argc, char** argv) {
    bool smoke = false;
    try {
        fs::path source, capture;
        for (int i = 1; i < argc; ++i) {
            const std::string_view arg(argv[i]);
            if (arg == "--smoke-test") {
                smoke = true;
                if (i + 1 < argc) capture = be::fromUtf8(argv[++i]);
            } else if (arg == "--story" && i + 1 < argc) source = be::fromUtf8(argv[++i]);
            else throw std::invalid_argument("Usage: bEngineTide [--story Tide.vn] [--smoke-test [image.png]]");
        }
        be::VideoSystem video;
        const auto assets = be::basePath() / "Tide";
        const auto profile = smoke ? fs::path{} : be::prefPath("Tide");
        auto log = be::makeLogger(smoke ? fs::path{} : profile / "Tide.log");
        SDL_SetLogOutputFunction([](void* ptr, int, SDL_LogPriority, const char* msg) {
            static_cast<spdlog::logger*>(ptr)->info("{}", msg);
        }, log.get());
        struct ResetLog { ~ResetLog() { SDL_SetLogOutputFunction(nullptr, nullptr); } } reset;
        be::Window window("海风来信  |  bEngine", smoke ? canvas : initialSize());
        be::Renderer2D renderer(window, canvas);
        Game game(renderer, assets, source.empty() ? assets / "Tide.vn" : source, profile, !source.empty());
        if (smoke) {
            game.tick(3);
            game.draw();
            if (!capture.empty()) renderer.capture(capture);
            renderer.present();
        } else run(game, window, renderer);
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        if (!smoke) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "海风来信", e.what(), nullptr);
        return 1;
    }
}
