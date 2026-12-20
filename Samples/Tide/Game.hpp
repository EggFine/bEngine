#pragma once

#include "Audio/AudioPlayer.hpp"
#include "Modules/VisualNovel/Playback.hpp"
#include "Renderer/Renderer2D.hpp"

#include <SDL3/SDL.h>
#include <set>

namespace tide {
namespace fs = std::filesystem;
using be::Color2D;
using be::Point2D;
using be::Rect2D;
using be::vn::Stage;

inline constexpr be::Extent canvas{1280, 720};

class Game {
public:
    Game(be::Renderer2D&, fs::path assets, fs::path script, fs::path profile, bool watch);
    void key(SDL_Keycode);
    void back();
    void pointer(Point2D, bool click);
    void wheel(int steps);
    void tick(float seconds);
    void draw();
    const be::vn::Story& story() const { return story_; }
    bool quit() const { return quit_; }
    bool toggleFullscreen{}; // Consumed by the window owner after input.

private:
    enum class Panel { None, History, Save, Load };
    using Mode = be::vn::Mode;
    enum class Action { Auto, Skip, History, Save, Load, Mute, Hide, Fullscreen,
                        Select, Restart, Back, Older, Newer };
    struct Button {
        Rect2D area;
        Action action;
        int index = 0;
    };

    be::Renderer2D& r_;
    fs::path assets_, script_, profile_;
    bool watch_;
    fs::file_time_type stamp_{};
    float poll_{};
    be::AudioPlayer audio_;
    be::vn::Story story_;
    Stage previous_;
    std::set<std::string> images_;
    std::array<std::string, 3> slots_;
    be::vn::Playback playback_;
    Panel panel_ = Panel::None;
    Point2D cursor_{-1, -1};
    int selected_ = 0;
    size_t scroll_{};
    float transition_{}, noticeTime_{};
    bool hidden_{}, muted_{}, quit_{};
    std::string notice_;

    void prepare(const be::vn::Story&);
    void entered(Stage previous, bool instant = false);
    void reload();
    void notice(std::string message);
    void proceed();
    bool revealed() const { return playback_.revealed(); }
    void open(Panel);
    fs::path slot(int index) const;
    void save(int index);
    void load(int index);
    void act(Action, int index = 0);
    int optionCount() const;
    std::vector<Button> buttons() const;
    void paintScene();
    void paintDialogue();
    void paintPanel();
    void paintButton(Button);
    void icon(Action, Point2D, Color2D);
};

} // namespace tide
