#pragma once

#include "Modules/VisualNovel/Reader.hpp"
#include "Renderer/Renderer2D.hpp"
#include "Audio/AudioPlayer.hpp"
#include "UI/MenuInput.hpp"
#include "UI/Drawing2D.hpp"

#include <array>
#include <map>
#include <optional>
#include <string_view>

namespace be::vn {

// Optional 2D front end. The headless Reader and Story have no SDL dependency.
inline constexpr Extent readerCanvas{1600, 900};
enum class Screen { Dialogue, History, Save, Load };
enum class Request { None, Title, Settings };
enum class Command {
    Next, Back, Up, Down, Left, Right, PreviousPage, NextPage, First, Last,
    Auto, Skip, History, Hide, Save, Load, Settings, Title, RetryChoice, Choose
};

struct ReaderStyle {
    Color2D paper{249, 247, 240, 244}, ink{32, 50, 58}, muted{79, 94, 96},
            accent{24, 90, 97}, marker{161, 62, 48}, highlight{226, 235, 230};
    std::string narration = "旁白";
    std::string voiceMark = "视角";
    std::string selectSound, confirmSound, transitionSound;
    std::string choicePrompt = "请选择";
    std::string finishText = "结束";
    std::vector<std::string> sidePanelScenes; // CGs with important details at lower right.
    std::vector<std::string> mirrorOnRight; // Portrait keys facing screen right by default.
    bool allowSettings = false;
    bool allowRetry = true;
    float portraitHeight = 1080;
    float transition = .35f;
    Color2D subtitle{252, 250, 243}, speaker{189, 225, 216}, shade{9, 17, 26};
};

struct DisplaySettings {
    bool motion = true;
    float textRate = 1, autoRate = 1;
    int textSize = 29;
    bool immersive = false;
    bool hints = true;
};

// A reusable dialogue flow with a stage presenter, autosave browser, log,
// confirmations and a toolbar. The host owns the window, menus and settings.
class ReaderUI {
public:
    ReaderUI(Renderer2D&, AudioPlayer&, Story, ReaderOptions, std::filesystem::path assets,
             ReaderStyle style = {});
    ~ReaderUI();
    ReaderUI(const ReaderUI&) = delete;
    ReaderUI& operator=(const ReaderUI&) = delete;

    void start();
    void browse(); // Load screen entered from the host title.
    void configure(DisplaySettings settings);
    void focusLost(bool lost);
    void suspend();
    void tick(float dt);
    void draw();
    void command(Command, size_t index = 0);
    void input(const ui::MenuEvent&);
    void pointer(Point2D, bool pressed);
    void wheel(int delta);
    Request takeRequest();

    const Reader& reader() const { return reader_; }
    Screen screen() const { return screen_; }
    bool hidden() const { return hidden_; }
    bool toolbarVisible() const;
    int selected() const { return selected_; }
    bool confirming() const { return prompt_ != Prompt::None; }
    size_t historyOffset() const { return logFirst_; }
    std::string_view notice() const { return toast_; }

private:
    enum class Prompt { None, Overwrite, Rewind, Title };
    enum class Control { Continue, Auto, Skip, Log, Save, Load, Hide, Options, Title,
                         Choice, Slot, Visit, Older, Newer, Back, Cancel, Accept, Retry };
    struct Button {
        Rect2D box;
        Control action;
        size_t index = 0;
    };
    Renderer2D& r_;
    ui::Drawing2D paint_{r_};
    AudioPlayer& audio_;
    Reader reader_;
    std::filesystem::path root_;
    ReaderStyle style_;
    DisplaySettings config_;
    Screen screen_ = Screen::Dialogue;
    Request request_ = Request::None;
    Prompt prompt_ = Prompt::None;
    size_t pendingIndex_{}, logFirst_{};
    int selected_{}, choiceFocus_{}, beforePrompt_{}, beforePanel_{};
    bool titleBrowser_{}, hidden_{}, unfocused_{};
    bool toolbarFocused_{};
    float toolbarTime_{}, toolbarOpened_{};
    static constexpr float toolbarEdge = 804.f;
    float clock_{}, toastTime_{}, hoverWait_{}, sceneTime_{}, headingTime_{};
    std::string toast_;
    std::vector<Button> buttons_, underModal_;
    std::vector<Bookmark> slots_;
    std::vector<LogEntry> entries_;
    std::map<std::string, std::string> textures_;
    std::optional<Stage> previous_;
    Stage stage_;
    size_t lastChoice() const;
    void layout();
    void collapseToolbar();
    void select(int index);
    void activate(Button);
    void open(Screen);
    void close();
    void prompt(Prompt, size_t index = 0);
    void dismiss(bool accept);
    void turn();
    void afterVisit(bool restored);
    void notify(std::string);
    void history(int shift);
    void writeSlot(size_t index);
    void playEffect(const std::string&);
    void preload(const Stage&);
    void releaseUnused();
    void scene(Rect2D, const Stage&, bool preview);
    void dialogue();
    void subtitles();
    void subtitleText(std::string_view text, Point2D position, TextStyle font,
                      float wrap = 0, size_t visible = std::string_view::npos);
    float toolbarOpacity() const;
    void panel();
    void modal();
    void drawChoice(const Button&, bool active);
    void toolbar(const Button&, bool active);
    bool compact() const;
};

} // namespace be::vn
