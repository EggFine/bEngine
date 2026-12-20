#pragma once

#include "Platform/Extent.hpp"
#include <memory>
#include <string>

struct SDL_Window;
union SDL_Event;

namespace be {

class VideoSystem final {
public:
    VideoSystem();
    ~VideoSystem();
    VideoSystem(const VideoSystem&) = delete;
    VideoSystem& operator=(const VideoSystem&) = delete;
};

struct WindowEvents {
    bool closeRequested{}, redraw{}, toggleFullscreen{};
    void process(const SDL_Event& event);
};

enum class WindowApi { Default, Vulkan };

// Single main window. All methods must be called on the video thread.
class Window final {
public:
    Window(const char* title, Extent size, WindowApi api = WindowApi::Default);
    [[nodiscard]] SDL_Window* handle() const { return window_.get(); }
    [[nodiscard]] Extent pixelSize() const;
    [[nodiscard]] bool isFullscreen() const;
    [[nodiscard]] bool isMinimized() const;
    void setTitle(const std::string& title);
    void show();
    void toggleFullscreen();

    // Block only when idle. A running renderer polls once per frame.
    [[nodiscard]] bool pollEvent(SDL_Event&, bool wait = false) const;
    [[nodiscard]] WindowEvents events(bool wait = false) const;

private:
    std::unique_ptr<SDL_Window, void (*)(SDL_Window*)> window_;
};

} // namespace be
