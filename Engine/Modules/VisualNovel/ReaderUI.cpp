#include "Modules/VisualNovel/ReaderUI.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace be::vn {
namespace {
constexpr size_t logPage = 4;
constexpr float hoverSeconds = 2.6f, leaveSeconds = .28f;
}
ReaderUI::ReaderUI(Renderer2D& r, AudioPlayer& audio, Story story, ReaderOptions options,
                   std::filesystem::path assets, ReaderStyle style)
    : r_(r), audio_(audio), reader_(std::move(story), std::move(options)),
      root_(std::move(assets)), style_(std::move(style)) {
    auto valid = [&](std::string_view s) {
        while (!s.empty()) if (!r_.hasGlyph(utf8::take(s))) throw std::runtime_error("Missing dialogue glyph");
    };
    for (const auto& p : reader_.story().pages()) {
        valid(p.text); valid(p.speaker); valid(p.turn); valid(p.changes.chapter);
        valid(p.changes.date); valid(p.changes.viewpoint);
        for (const auto& c : p.choices) valid(c.caption);
        // Fail early on a typo without preloading every texture in the game.
        auto check = [&](const std::string& id, const char* extension) {
            if (!id.empty() && id != "-" && !std::filesystem::is_regular_file(root_ / (id + extension)))
                throw std::runtime_error("Missing story asset: " + id + extension);
        };
        check(p.changes.background, ".png");
        for (const auto& actor : p.changes.portraits) check(actor, ".png");
        check(p.changes.music, ".wav"); check(p.sound, ".wav"); check(p.voice, ".wav");
    }
    layout();
}
ReaderUI::~ReaderUI() {
    for (const auto& [id, key] : textures_) r_.unloadImage(key);
}

void ReaderUI::configure(DisplaySettings settings) {
    if (!(settings.textRate >= 0 && settings.textRate <= 20 && settings.autoRate > 0 &&
          settings.autoRate <= 20 && settings.textSize >= 20 && settings.textSize <= 38))
        throw std::invalid_argument("Invalid dialogue settings");
    if (config_.immersive != settings.immersive) {
        toolbarFocused_ = false;
        toolbarTime_ = headingTime_ = 0;
        if (screen_ == Screen::Dialogue && !confirming()) {
            selected_ = reader_.choosing() ? choiceFocus_ : 0;
            layout();
        }
    }
    config_ = settings;
}

bool ReaderUI::toolbarVisible() const {
    return !hidden_ && screen_ == Screen::Dialogue &&
        (!config_.immersive || toolbarFocused_ || toolbarTime_ > 0);
}

void ReaderUI::collapseToolbar() {
    toolbarFocused_ = false;
    toolbarTime_ = 0;
    if (!config_.immersive || screen_ != Screen::Dialogue || confirming()) return;
    // A confirm press must never trigger an invisible toolbar action.
    selected_ = reader_.choosing() ? choiceFocus_ : 0;
}

void ReaderUI::suspend() { reader_.pause(); hidden_ = false; collapseToolbar(); }
void ReaderUI::focusLost(bool lost) {
    unfocused_ = lost;
    if (lost) { reader_.pause(); collapseToolbar(); }
}

Request ReaderUI::takeRequest() {
    const auto result = std::exchange(request_, Request::None);
    if (result == Request::Title) {
        audio_.stop(Channel::Music);
        audio_.stop(Channel::Voice);
        previous_.reset();
        stage_ = {};
        slots_.clear();
        entries_.clear();
        releaseUnused();
    }
    return result;
}
void ReaderUI::playEffect(const std::string& name) {
    if (!name.empty() && !unfocused_ && audio_.available()) audio_.play(Channel::Effect, root_ / (name + ".wav"));
}
void ReaderUI::notify(std::string s) { toast_ = std::move(s); toastTime_ = 1.65f; }

void ReaderUI::start() {
    reader_.restart();
    stage_ = {};
    previous_.reset();
    audio_.stop(Channel::Music);
    afterVisit(false);
}
void ReaderUI::browse() {
    titleBrowser_ = true;
    open(Screen::Load);
}

void ReaderUI::afterVisit(bool restored) {
    const auto& s = reader_.story();
    const auto& now = s.stage();
    const bool change = now.date != stage_.date || now.viewpoint != stage_.viewpoint;
    const bool moving = !restored && config_.motion && reader_.playback().mode() != Mode::Skip;
    if (config_.immersive) {
        if (restored || change || stage_.chapter != now.chapter)
            headingTime_ = reader_.playback().mode() == Mode::Skip ? 0.f : 2.8f;
    } else headingTime_ = moving && change ? .92f : 0.f;
    toolbarFocused_ = false;
    toolbarTime_ = 0;
    if (stage_ != now || restored) {
        previous_ = moving && !stage_.background.empty() ? std::optional<Stage>(stage_) : std::nullopt;
        sceneTime_ = 0;
    }
    if (restored || stage_.music != now.music) {
        audio_.stop(Channel::Music);
        if (!now.music.empty()) audio_.play(Channel::Music, root_ / (now.music + ".wav"), true);
    }
    audio_.stop(Channel::Voice);
    if (restored) audio_.stop(Channel::Effect);
    if (reader_.playback().mode() != Mode::Skip) {
        if (!s.current().voice.empty()) audio_.play(Channel::Voice, root_ / (s.current().voice + ".wav"));
        if (!restored) {
            if (!s.current().sound.empty()) playEffect(s.current().sound);
            else if (change) playEffect(style_.transitionSound);
        }
    }
    stage_ = now;
    screen_ = Screen::Dialogue;
    prompt_ = Prompt::None;
    titleBrowser_ = hidden_ = false;
    selected_ = choiceFocus_ = 0;
    toastTime_ = 0;
    entries_.clear();
    slots_.clear();
    preload(stage_);
    releaseUnused();
    layout();
}

void ReaderUI::tick(float dt) {
    if (unfocused_) return;
    clock_ += dt;
    toastTime_ = ui::countdown(toastTime_, dt);
    hoverWait_ = ui::countdown(hoverWait_, dt);
    if (screen_ != Screen::Dialogue || hidden_ || confirming() || request_ != Request::None) return;
    sceneTime_ += dt;
    if (previous_ && (sceneTime_ >= style_.transition || !config_.motion)) {
        previous_.reset();
        releaseUnused();
    }
    headingTime_ = ui::countdown(headingTime_, dt);
    if (toolbarTime_ > 0 && !toolbarFocused_) {
        toolbarTime_ = ui::countdown(toolbarTime_, dt);
        if (!toolbarTime_) collapseToolbar();
    }
    if (reader_.tick(dt, audio_.playing(Channel::Voice), config_.textRate, config_.autoRate)) afterVisit(false);
    if (reader_.storageError()) {
        reader_.clearError();
        notify("无法写入阅读记录");
    }
}

void ReaderUI::turn() {
    if (reader_.playback().mode() != Mode::Manual) { reader_.pause(); return; }
    using enum AdvanceResult;
    switch (reader_.advance()) {
    case Advanced: afterVisit(false); break;
    case Revealed: if (!config_.immersive) headingTime_ = 0; break;
    case Finished: request_ = Request::Title; break;
    case AwaitingChoice: collapseToolbar(); selected_ = 0; layout(); break;
    }
}

size_t ReaderUI::lastChoice() const {
    const auto& s = reader_.story();
    const auto history = s.history();
    for (size_t i = history.size() - 1; i > 0; --i)
        if (!s.pages()[history[i - 1]].choices.empty()) return i - 1;
    return history.size();
}

void ReaderUI::open(Screen page) {
    collapseToolbar();
    reader_.pause();
    toastTime_ = 0;
    // Return to dialogue, not the toolbar action that opened this panel.
    beforePanel_ = reader_.choosing() && size_t(selected_) < reader_.story().current().choices.size()
        ? selected_ : 0;
    selected_ = 0;
    screen_ = page;
    if (page == Screen::History) {
        const size_t n = reader_.logSize();
        logFirst_ = n > logPage ? n - logPage : 0;
        entries_ = reader_.log(logFirst_, logPage);
        if (!entries_.empty()) selected_ = int(entries_.size()) - 1;
    } else {
        slots_.clear();
        for (size_t i = 0; i < reader_.slotCount(); ++i) {
            auto info = reader_.inspect(i);
            if (info.state == SlotState::Available) preload(info.stage);
            slots_.push_back(std::move(info));
        }
        if (page == Screen::Save) selected_ = 1;
        else {
            const auto first = std::find_if(slots_.begin(), slots_.end(),
                [](const auto& s) { return s.state == SlotState::Available; });
            if (first != slots_.end()) selected_ = int(first - slots_.begin());
        }
    }
    layout();
}

void ReaderUI::close() {
    if (titleBrowser_) { request_ = Request::Title; return; }
    screen_ = Screen::Dialogue;
    slots_.clear(); entries_.clear(); releaseUnused();
    selected_ = beforePanel_;
    toastTime_ = 0;
    layout();
}

void ReaderUI::history(int shift) {
    const int maxStart = std::max(0, int(reader_.logSize()) - int(logPage));
    logFirst_ = size_t(std::clamp(int(logFirst_) + shift, 0, maxStart));
    entries_ = reader_.log(logFirst_, logPage);
    selected_ = 0;
    layout();
}

void ReaderUI::writeSlot(size_t slot) {
    if (reader_.save(slot)) { close(); notify("进度已保存"); }
    else notify("保存失败");
}

void ReaderUI::prompt(Prompt kind, size_t index) {
    collapseToolbar();
    reader_.pause();
    prompt_ = kind;
    beforePrompt_ = selected_;
    underModal_ = buttons_;
    pendingIndex_ = index;
    selected_ = 0;
    layout();
}

void ReaderUI::dismiss(bool accept) {
    auto kind = std::exchange(prompt_, Prompt::None);
    underModal_.clear();
    selected_ = beforePrompt_;
    layout();
    if (!accept) return;
    if (kind == Prompt::Overwrite) writeSlot(pendingIndex_);
    else if (kind == Prompt::Rewind && reader_.rewind(pendingIndex_)) afterVisit(true);
    else if (kind == Prompt::Title) request_ = Request::Title;
}

void ReaderUI::select(int i) {
    if (selected_ == i) return;
    selected_ = i;
    if (!confirming() && (reader_.choosing() || screen_ == Screen::Load || screen_ == Screen::Save)) layout();
    const bool hoveringBar = config_.immersive && toolbarTime_ > 0 && screen_ == Screen::Dialogue;
    if (!hoveringBar && hoverWait_ <= 0) { playEffect(style_.selectSound); hoverWait_ = .075f; }
}

void ReaderUI::activate(Button b) {
    using enum Control;
    switch (b.action) {
    case Continue: turn(); break;
    case Choice:
        if (reader_.choose(b.index)) { playEffect(style_.confirmSound); afterVisit(false); }
        break;
    case Auto:
        if (!reader_.toggle(Mode::Auto)) notify("请手动确认");
        collapseToolbar();
        break;
    case Skip:
        if (!reader_.toggle(Mode::Skip)) {
            reader_.pause();
            notify(reader_.canAuto() ? "未读内容，已停止快进" : "请手动确认");
        }
        collapseToolbar();
        break;
    case Log: open(Screen::History); break;
    case Save: open(Screen::Save); break;
    case Load: open(Screen::Load); break;
    case Options:
        if (style_.allowSettings) {
            suspend();
            if (!config_.immersive) select(0);
            request_ = Request::Settings;
        }
        break;
    case Title: prompt(Prompt::Title); break;
    case Hide: reader_.pause(); collapseToolbar(); hidden_ = true; break;
    case Visit:
        if (b.index + 1 == reader_.story().history().size()) close();
        else prompt(Prompt::Rewind, b.index);
        break;
    case Retry: prompt(Prompt::Rewind, lastChoice()); break;
    case Slot:
        if (screen_ == Screen::Load) {
            if (reader_.load(b.index)) { afterVisit(true); notify("已读取进度"); }
            else notify(slots_[b.index].state == SlotState::Empty ? "此处尚未存档" : "存档无法读取");
        } else if (b.index > 0) {
            if (slots_[b.index].state == SlotState::Empty) writeSlot(b.index);
            else prompt(Prompt::Overwrite, b.index);
        }
        break;
    case Older: history(-int(logPage)); break;
    case Newer: history(int(logPage)); break;
    case Back: close(); break;
    case Cancel: dismiss(false); break;
    case Accept: dismiss(true); break;
    }
}

void ReaderUI::command(Command k, size_t index) {
    if (unfocused_ || request_ != Request::None) return;
    using enum Command;
    if (hidden_) { hidden_ = false; return; }
    if (k == Back) {
        if (confirming()) dismiss(false);
        else if (screen_ != Screen::Dialogue) close();
        else if (config_.immersive && toolbarVisible()) collapseToolbar();
        else if (reader_.playback().mode() != Mode::Manual) reader_.pause();
        else prompt(Prompt::Title);
        return;
    }
    if (k == Next) { activate(buttons_.at(selected_)); return; }
    if (screen_ == Screen::History && !confirming()) {
        switch (k) {
        case History: return close();
        case PreviousPage: return history(-int(logPage));
        case NextPage: return history(int(logPage));
        case First: return history(-int(reader_.logSize()));
        case Last: return history(int(reader_.logSize()));
        default: break;
        }
    }
    if (k == Up || k == Down || k == Left || k == Right) {
        const int first = screen_ == Screen::Save && !confirming() ? 1 : 0;
        const int delta = k == Up || k == Left ? -1 : 1;
        if (screen_ == Screen::History && !confirming()) {
            if (k == Left || k == Right) return history(delta * int(logPage));
            if (selected_ == 0 && k == Up && logFirst_) return history(-1);
            if (selected_ + 1 == int(entries_.size()) && k == Down &&
                logFirst_ + entries_.size() < reader_.logSize()) {
                history(1);
                select(int(entries_.size()) - 1);
                return;
            }
        }
        select(ui::wrapFocus(selected_, delta, first, int(buttons_.size())));
        if (config_.immersive && screen_ == Screen::Dialogue && !confirming()) {
            const auto action = buttons_[selected_].action;
            toolbarFocused_ = action != Control::Continue && action != Control::Choice;
            toolbarTime_ = 0;
        }
        return;
    }
    if (confirming() || screen_ != Screen::Dialogue) return;
    switch (k) {
    case Skip: activate({{}, Control::Skip}); break;
    case Auto: activate({{}, Control::Auto}); break;
    case History: case PreviousPage: open(Screen::History); break;
    case Hide: activate({{}, Control::Hide}); break;
    case Settings: activate({{}, Control::Options}); break;
    case Title: prompt(Prompt::Title); break;
    case Save: open(Screen::Save); break;
    case Load: open(Screen::Load); break;
    case Choose:
        if (reader_.choosing() && index < reader_.story().current().choices.size())
            activate({{}, Control::Choice, index});
        break;
    case RetryChoice:
        if (style_.allowRetry && lastChoice() < reader_.story().history().size())
            activate({{}, Control::Retry});
        break;
    default: break;
    }
}

void ReaderUI::input(const ui::MenuEvent& e) {
    using enum Command;
    if (e.kind == ui::MenuEvent::Pointer) return pointer(e.position, e.pressed);
    if (e.kind == ui::MenuEvent::Wheel) return wheel(e.wheel);
    if (e.kind == ui::MenuEvent::Focus) return focusLost(!e.focused);
    if (e.kind == ui::MenuEvent::Key && !confirming()) {
        if (e.key == SDLK_PAGEUP) return command(PreviousPage);
        if (e.key == SDLK_PAGEDOWN) return command(NextPage);
        if (e.key == SDLK_HOME) return command(First);
        if (e.key == SDLK_END) return command(Last);
        if (e.key == SDLK_BACKSPACE && !e.repeat) return command(Back);
        if (screen_ == Screen::Dialogue && (e.key == SDLK_A || e.key == SDLK_S)) {
            if (!e.repeat) command(e.key == SDLK_A ? Auto : Skip);
            return;
        }
        if (!e.repeat) {
            if (e.key == SDLK_H) return command(History);
            if (e.key == SDLK_TAB) return command(Hide);
            if (e.key == SDLK_F5) return command(Save);
            if (e.key == SDLK_F9) return command(Load);
            if (e.key == SDLK_F2) return command(Settings);
            if (e.key == SDLK_R) return command(RetryChoice);
            if (e.key >= SDLK_1 && e.key <= SDLK_9) return command(Choose, e.key - SDLK_1);
        }
    } else if (e.kind == ui::MenuEvent::Button && e.device == ui::Device::Pad) {
        switch (e.button) {
        case SDL_GAMEPAD_BUTTON_NORTH: return command(History);
        case SDL_GAMEPAD_BUTTON_WEST: return command(Hide);
        case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return command(Save);
        case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return command(Load);
        }
    }
    switch (e.direction) {
    case Navigation::Up: command(Up); break;
    case Navigation::Down: command(Down); break;
    case Navigation::Left: command(Left); break;
    case Navigation::Right: command(Right); break;
    case Navigation::Confirm: command(Next); break;
    case Navigation::Back: command(Back); break;
    default: break;
    }
}

void ReaderUI::wheel(int delta) {
    if (!delta || confirming() || hidden_ || unfocused_) return;
    if (screen_ == Screen::History) history(delta > 0 ? -1 : 1);
    else if (screen_ == Screen::Dialogue && delta > 0) open(Screen::History);
    else if (screen_ != Screen::Dialogue) command(delta > 0 ? Command::Up : Command::Down);
}

void ReaderUI::pointer(Point2D p, bool pressed) {
    if (!Rect2D{0, 0, 1600, 900}.contains(p) || unfocused_ || request_ != Request::None) return;
    if (hidden_) { if (pressed) hidden_ = false; return; }
    if (config_.immersive && screen_ == Screen::Dialogue && !confirming()) {
        const bool active = toolbarVisible();
        const bool pinned = toolbarFocused_;
        toolbarFocused_ = false;
        if (p.y >= toolbarEdge) {
            if (!active || pinned) toolbarOpened_ = pinned ? clock_ - 1.f : clock_;
            toolbarTime_ = hoverSeconds;
            // Touch or a click without a preceding hover reveals the bar only.
            if (pressed && (!active || toolbarOpacity() < .25f)) return;
        } else if (active) {
            const float remaining = pinned ? leaveSeconds : std::min(leaveSeconds, toolbarTime_);
            if (pinned) toolbarOpened_ = clock_ - 1.f;
            collapseToolbar();
            if (config_.motion && !pressed) toolbarTime_ = remaining;
        }
    }
    for (int i = 0; i < int(buttons_.size()); ++i) {
        const auto b = buttons_[i];
        if (!b.box.contains(p) || (screen_ == Screen::Save && b.action == Control::Slot && !b.index)) continue;
        select(i);
        if (pressed) activate(b);
        return;
    }
    if (!confirming() && screen_ == Screen::Dialogue && !reader_.choosing()) {
        selected_ = 0;
        if (pressed) turn();
    }
}
} // namespace be::vn
