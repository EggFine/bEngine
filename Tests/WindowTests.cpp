#include "Core/Log.hpp"
#include "Platform/Window.hpp"
#include "Platform/Input.hpp"
#include "Platform/Gamepad.hpp"
#include "Platform/Paths.hpp"
#include "Core/Utf8.hpp"
#include "UI/Navigation.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

namespace {

void require(bool condition, const char* reason) {
    if (!condition) {
        throw std::runtime_error(reason);
    }
}

void testLogging() {
    const auto suffix = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const auto name = u8"bEngine-日志-" + std::u8string(suffix.begin(), suffix.end());
    const auto dir = std::filesystem::temp_directory_path() / name;
    const auto path = dir / "test.log";
    {
        auto logger = be::makeLogger(path);
        logger->info("bEngine test {}", 42);
    }
    std::ifstream file(path);
    std::string line;
    require(std::getline(file, line) && line.find("bEngine test 42") != std::string::npos,
            "Missing log entry or Unicode path support");
    file.close();

    // A regular file cannot be a parent directory. Losing a file sink must
    // not keep a window from opening.
    auto fallback = be::makeLogger(path / "invalid.log");
    require(!fallback->sinks().empty(), "Logger has no fallback sink");
    std::filesystem::remove(path);
    std::filesystem::remove(dir);
}

void pushKey(SDL_WindowID id, SDL_Keycode key, SDL_Keymod mod = SDL_KMOD_NONE, bool repeat = false) {
    SDL_Event event{};
    event.type = SDL_EVENT_KEY_DOWN;
    event.key.windowID = id;
    event.key.key = key;
    event.key.scancode = SDL_GetScancodeFromKey(key,nullptr);
    event.key.mod = mod;
    event.key.repeat = repeat;
    require(SDL_PushEvent(&event), "Could not enqueue key");
}

void testWindow() {
    be::VideoSystem video;
    be::Window window("bEngine tests", {800, 450});
    const SDL_WindowID id = SDL_GetWindowID(window.handle());
    require(id != 0, "No window ID");
    require(window.pixelSize() == be::Extent{800, 450}, "Unexpected initial size");
    require(!window.isFullscreen(), "Expected windowed startup");
    window.show();
    require(SDL_SetWindowSize(window.handle(), 960, 540), "Resize failed");
    require(window.events(true).redraw, "Resize did not request redraw");
    require(window.pixelSize() == be::Extent{960, 540}, "Pixel size did not change");

    pushKey(id, SDLK_F11);
    pushKey(id, SDLK_F11, SDL_KMOD_NONE, true);
    pushKey(id + 1, SDLK_ESCAPE);
    auto events = window.events(true);
    require(events.toggleFullscreen && !events.closeRequested, "Key repeat or window filtering failed");

    pushKey(id, SDLK_RETURN, SDL_KMOD_ALT);
    require(window.events(true).toggleFullscreen, "Alt+Enter ignored");
    pushKey(id, SDLK_ESCAPE);
    require(!window.events(true).closeRequested, "Game must decide Escape action");
    pushKey(id, SDLK_W);
    SDL_Event key{};
    while (window.pollEvent(key) && key.type != SDL_EVENT_KEY_DOWN) {}
    require(key.type == SDL_EVENT_KEY_DOWN && key.key.key == SDLK_W, "Missed keyboard event");
    be::KeyPresses presses;
    presses.press(key.key);
    require(presses.down(SDL_SCANCODE_W, window.handle()), "Lost tap");
    presses.clear();
    require(!presses.down(SDL_SCANCODE_W, window.handle()), "Sticky tap");
    SDL_Event close{};
    close.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
    close.window.windowID = id;
    require(SDL_PushEvent(&close) && window.events(true).closeRequested, "Close request ignored");
    SDL_Event quit{};
    quit.type = SDL_EVENT_QUIT;
    require(SDL_PushEvent(&quit) && window.events(true).closeRequested, "Quit event ignored");
}

void testFiles() {
    namespace fs = std::filesystem;
    const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const auto root = fs::temp_directory_path() / be::fromUtf8("引擎-" + stamp);
    require(fs::create_directory(root), "Cannot create temporary directory");
    const auto file = root / "slot.sav";
    require(be::fromUtf8(be::pathText(file)) == file, "Path conversion");
    be::writeFileReplacing(file, "old");
    be::writeFileReplacing(file, std::string_view("a\0b", 3));
    require(be::readFile(file, 3) == std::string("a\0b", 3), "Binary replacement");
    bool refused = false;
    try { (void)be::readFile(file, 2); } catch (const std::exception&) { refused = true; }
    require(refused, "Ignored file size limit");
    fs::create_directory(root / "occupied");
    refused = false;
    try { be::writeFileReplacing(root / "occupied", "new"); }
    catch (const std::exception&) { refused = true; }
    require(refused && !fs::exists(root / "occupied.tmp"), "Failed rename left temporary file");
    fs::remove(root / "occupied");
    fs::remove(file);
    fs::remove(root);
    require(be::utf8::excerpt("中文🌊!",3) == "中文🌊…" && be::utf8::excerpt("好",1)=="好", "UTF-8 preview");
}

void testGamepads() {
    be::VideoSystem video;
    be::Gamepad pad;
    if (pad) return; // Never disconnect a user's controller.
    SDL_VirtualJoystickDesc desc{};
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    auto device = [&](Uint32 type, SDL_JoystickID id) {
        SDL_Event event{};
        event.type = type;
        event.gdevice.which = id;
        return pad.handleDevice(event);
    };
    const auto first = SDL_AttachVirtualJoystick(&desc);
    const auto second = SDL_AttachVirtualJoystick(&desc);
    require(first && second, "Virtual gamepads unavailable");
    require(device(SDL_EVENT_GAMEPAD_ADDED, first) && pad.accepts(first), "Open first gamepad");
    require(!device(SDL_EVENT_GAMEPAD_ADDED, second) && !pad.accepts(second), "Second stole input");
    require(SDL_DetachVirtualJoystick(first), "Detach first gamepad");
    require(device(SDL_EVENT_GAMEPAD_REMOVED, first) && pad.accepts(second), "Gamepad failover");
    require(SDL_DetachVirtualJoystick(second), "Detach second gamepad");
    require(device(SDL_EVENT_GAMEPAD_REMOVED, second) && !pad && pad.axis(SDL_GAMEPAD_AXIS_LEFTX)==0,
            "Stale controller input");
}

void testNavigation() {
    using N = be::Navigation;
    be::MenuStick stick;
    require(stick.poll(0, 1, 0) == N::Down && stick.poll(0, 1, .2f) == N::None &&
            stick.poll(0, 1, .2f) == N::Down, "Menu repeat");
    stick.reset();
    require(stick.latch(SDL_GAMEPAD_AXIS_LEFTX, 25000) == N::Right &&
            stick.latch(SDL_GAMEPAD_AXIS_LEFTX, 28000) == N::None &&
            stick.latch(SDL_GAMEPAD_AXIS_LEFTX, 0) == N::None &&
            stick.latch(SDL_GAMEPAD_AXIS_LEFTY, -24000) == N::Up, "Menu latch");
    require(be::menuButton(SDL_GAMEPAD_BUTTON_START)==N::None &&
            be::menuButton(SDL_GAMEPAD_BUTTON_SOUTH)==N::Confirm, "Start belongs to game");
    require(be::ui::wrapFocus(1, -1, 1, 4)==3 && be::ui::wrapFocus(3, 1, 1, 4)==1, "Focus wrapping");
    require(be::ui::sliderValue(.54f, 0, 100, 5)==55 &&
            !be::ui::contains(1, 2, 3, 4, 4, 3), "UI boundaries");
}

} // namespace

int main(int, char**) {
    try {
        testLogging();
        testFiles();
        testNavigation();
        testGamepads();
        testWindow();
        require(SDL_WasInit(SDL_INIT_VIDEO) == 0, "Video subsystem leaked");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
