#include "Platform/Window.hpp"

#include <SDL3/SDL.h>
#include "Platform/Input.hpp"
#include <stdexcept>

namespace {

void check(bool ok, const char* operation) {
    if (!ok) {
        throw std::runtime_error(std::string(operation) + ": " + SDL_GetError());
    }
}

} // namespace

namespace be {

VideoSystem::VideoSystem() {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        const std::string reason = SDL_GetError();
        SDL_Quit();
        throw std::runtime_error("SDL_Init: " + reason);
    }
}

VideoSystem::~VideoSystem() {
    SDL_Quit();
}

Window::Window(const char* title, Extent size, WindowApi api)
    : window_(SDL_CreateWindow(title, size.width, size.height,
                              SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN |
                                  (api == WindowApi::Vulkan ? SDL_WINDOW_VULKAN : 0)),
              SDL_DestroyWindow) {
    check(window_ != nullptr, "SDL_CreateWindow");
    check(SDL_SetWindowMinimumSize(handle(), 640, 360), "SDL_SetWindowMinimumSize");
}

Extent Window::pixelSize() const {
    Extent size{};
    check(SDL_GetWindowSizeInPixels(handle(), &size.width, &size.height), "SDL_GetWindowSizeInPixels");
    return size;
}

bool Window::isFullscreen() const {
    return (SDL_GetWindowFlags(handle()) & SDL_WINDOW_FULLSCREEN) != 0;
}

bool Window::isMinimized() const {
    return (SDL_GetWindowFlags(handle()) & SDL_WINDOW_MINIMIZED) != 0;
}

void Window::setTitle(const std::string& title) {
    check(SDL_SetWindowTitle(handle(), title.c_str()), "SDL_SetWindowTitle");
}

void Window::show() {
    check(SDL_ShowWindow(handle()), "SDL_ShowWindow");
}

void Window::toggleFullscreen() {
    check(SDL_SetWindowFullscreen(handle(), !isFullscreen()), "SDL_SetWindowFullscreen");
}

bool Window::pollEvent(SDL_Event& event, bool wait) const {
    const auto id = SDL_GetWindowID(handle());
    for (;;) {
        if (wait) check(SDL_WaitEvent(&event), "SDL_WaitEvent");
        else if (!SDL_PollEvent(&event)) return false;
        SDL_WindowID source = 0;
        if (event.type >= SDL_EVENT_WINDOW_FIRST && event.type <= SDL_EVENT_WINDOW_LAST)
            source = event.window.windowID;
        else switch (event.type) {
        case SDL_EVENT_KEY_DOWN: case SDL_EVENT_KEY_UP: source = event.key.windowID; break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN: case SDL_EVENT_MOUSE_BUTTON_UP: source = event.button.windowID; break;
        case SDL_EVENT_MOUSE_MOTION: source = event.motion.windowID; break;
        case SDL_EVENT_MOUSE_WHEEL: source = event.wheel.windowID; break;
        default: break;
        }
        if (!source || source == id) return true;
    }
}

void WindowEvents::process(const SDL_Event& event) {
    switch (event.type) {
    case SDL_EVENT_QUIT: case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        closeRequested = true;
        break;
    case SDL_EVENT_KEY_DOWN:
        if (fullscreenShortcut(event.key)) toggleFullscreen = !toggleFullscreen;
        break;
    case SDL_EVENT_WINDOW_SHOWN:
    case SDL_EVENT_WINDOW_EXPOSED:
    case SDL_EVENT_WINDOW_RESIZED:
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
    case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
    case SDL_EVENT_WINDOW_RESTORED:
    case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
    case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
        redraw = true;
        break;
    default: break;
    }
}

WindowEvents Window::events(bool wait) const {
    WindowEvents result;
    SDL_Event event{};
    while (pollEvent(event, wait)) {
        wait = false;
        result.process(event);
    }
    return result;
}
} // namespace be
