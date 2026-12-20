#include "Game.hpp"
#include "Core/Utf8.hpp"

#include "Core/File.hpp"
#include "Modules/VisualNovel/Dialogue.hpp"
#include <algorithm>
#include <stdexcept>

namespace tide {
namespace {
using be::Channel;
using be::vn::Story;

std::string readFile(const fs::path& file) { return be::readFile(file, 16 * 1024 * 1024); }
} // namespace

Game::Game(be::Renderer2D& r, fs::path assets, fs::path script, fs::path profile, bool watch)
    : r_(r), assets_(std::move(assets)), script_(std::move(script)), profile_(std::move(profile)),
      watch_(watch), stamp_(fs::last_write_time(script_)), story_(Story::parse(readFile(script_))) {
    r_.setFont(assets_ / "Tide.ttf");
    prepare(story_);
    audio_.volume(Channel::Music, .52f);
    audio_.volume(Channel::Effect, .5f);
    entered({});
}

void Game::prepare(const Story& story) {
    const auto image = [&](const std::string& key) {
        if (!key.empty() && key != "-" && !images_.contains(key)) {
            r_.loadImage(key, assets_ / (key + ".png"));
            images_.insert(key);
        }
    };
    const auto checkText = [&](std::string_view s) {
        while (!s.empty()) {
            if (!r_.hasGlyph(be::utf8::take(s))) throw std::runtime_error("Missing character in Tide.ttf");
        }
    };
    for (const auto& page : story.pages()) {
        image(page.changes.background);
        for (const auto& p : page.changes.portraits) image(p);
        for (const auto* cue : {&page.changes.music, &page.sound, &page.voice}) {
            if (!cue->empty() && *cue != "-" && !fs::is_regular_file(assets_ / (*cue + ".wav")))
                throw std::runtime_error("Missing WAV: " + *cue);
        }
        checkText(page.text);
        checkText(page.speaker);
        if (r_.measure(page.text, {26, {}, 1, 39}, 1050).y > 117 ||
            r_.measure(page.speaker, {26, {}, 3}).x > 540 || page.choices.size() > 5)
            throw std::runtime_error("Page too long for Tide layout: " + page.id);
        for (const auto& c : page.choices) {
            checkText(c.caption);
            if (r_.measure(c.caption, {22, {}, 1}).x > 424)
                throw std::runtime_error("Choice too long: " + page.id);
        }
    }
}

void Game::entered(Stage before, bool instant) {
    previous_ = std::move(before);
    const auto& stage = story_.stage();
    const auto& page = story_.current();
    if (previous_.music != stage.music || !audio_.playing(Channel::Music)) {
        audio_.stop(Channel::Music);
        if (!stage.music.empty()) audio_.play(Channel::Music, assets_ / (stage.music + ".wav"), true);
    }
    audio_.stop(Channel::Voice);
    if (!page.voice.empty()) audio_.play(Channel::Voice, assets_ / (page.voice + ".wav"));
    if (!instant && !page.sound.empty()) audio_.play(Channel::Effect, assets_ / (page.sound + ".wav"));
    if (instant) audio_.stop(Channel::Effect);
    playback_.enter(page, instant);
    transition_ = instant ? 1.f : 0.f;
    selected_ = 0;
    hidden_ = false;
    panel_ = Panel::None;
}

void Game::notice(std::string message) {
    notice_ = std::move(message);
    noticeTime_ = 2.1f;
}

void Game::reload() {
    try {
        auto candidate = Story::parse(readFile(script_));
        candidate.restore(story_.snapshot());
        prepare(candidate);
        auto before = story_.stage();
        story_ = std::move(candidate);
        entered(std::move(before), true);
        notice("剧本已更新");
    } catch (const std::exception& e) {
        SDL_Log("Reload failed: %s", e.what());
        notice("剧本更新失败，保留原进度");
    }
}

fs::path Game::slot(int i) const {
    return profile_ / ("slot" + std::to_string(i + 1) + ".sav");
}

void Game::save(int i) {
    try {
        fs::create_directories(profile_);
        be::writeFileReplacing(slot(i), story_.snapshot());
        open(Panel::None);
        notice("已保存到存档 " + std::to_string(i + 1));
    } catch (const std::exception& e) {
        SDL_Log("Save failed: %s", e.what());
        notice("保存失败");
    }
}

void Game::load(int i) {
    try {
        auto before = story_.stage();
        story_.restore(readFile(slot(i)));
        entered(std::move(before), true);
        notice("已读取存档 " + std::to_string(i + 1));
    } catch (const std::exception& e) {
        SDL_Log("Load failed: %s", e.what());
        notice("存档为空或与剧本不兼容");
    }
}

void Game::open(Panel panel) {
    playback_.pause();
    hidden_ = false;
    panel_ = panel;
    scroll_ = 0;
    selected_ = 0;
    if (panel == Panel::Load || panel == Panel::Save) {
        auto preview = story_;
        for (int i = 0; i < int(slots_.size()); ++i) {
            try {
                if (!fs::exists(slot(i))) slots_[i] = "空存档";
                else {
                    preview.restore(readFile(slot(i)));
                    slots_[i] = be::utf8::excerpt(preview.current().text, 27);
                }
            } catch (const std::exception&) {
                slots_[i] = "存档不可用";
            }
        }
    }
}

void Game::proceed() {
    if (hidden_) { hidden_ = false; return; }
    auto before = story_.stage();
    if (be::vn::advanceDialogue(story_, playback_) == be::vn::AdvanceResult::Advanced)
        entered(std::move(before));
}

int Game::optionCount() const {
    if (panel_ == Panel::Save || panel_ == Panel::Load) return int(slots_.size());
    return panel_ == Panel::None && revealed() ? int(story_.current().choices.size()) : 0;
}

void Game::tick(float dt) {
    if (watch_ && (poll_ += dt) >= .35f) {
        poll_ = 0;
        std::error_code ec;
        auto stamp = fs::last_write_time(script_, ec);
        if (!ec && stamp != stamp_) {
            stamp_ = stamp;
            reload();
        }
    }
    noticeTime_ -= dt;
    if (hidden_ || panel_ != Panel::None) return;
    transition_ = std::min(1.f, transition_ + dt * 2.5f);
    if (playback_.tick(dt, audio_.playing(Channel::Voice))) proceed();
}

void Game::act(Action action, int index) {
    switch (action) {
    case Action::Auto:
    case Action::Skip:
        playback_.toggle(action == Action::Auto ? Mode::Auto : Mode::Skip);
        break;
    case Action::Select: {
        if (index < 0 || index >= optionCount()) return;
        if (panel_ == Panel::Save) save(index);
        else if (panel_ == Panel::Load) load(index);
        else {
            auto before = story_.stage();
            if (story_.choose(size_t(index))) entered(std::move(before));
        }
        break;
    }
    case Action::Restart: {
        auto before = story_.stage();
        story_.restart();
        entered(std::move(before));
        break;
    }
    case Action::History: open(Panel::History); break;
    case Action::Save: open(Panel::Save); break;
    case Action::Load: open(Panel::Load); break;
    case Action::Hide: hidden_ = !hidden_; playback_.pause(); break;
    case Action::Fullscreen: toggleFullscreen = true; break;
    case Action::Mute:
        if (!audio_.available()) { notice("音频设备不可用"); break; }
        muted_ = !muted_;
        audio_.mute(muted_);
        break;
    case Action::Older: wheel(1); break;
    case Action::Newer: wheel(-1); break;
    case Action::Back: open(Panel::None); break;
    }
}

void Game::back() {
    if (panel_ != Panel::None) open(Panel::None);
    else if (playback_.mode() != Mode::Manual) playback_.pause();
    else act(Action::Hide);
}

void Game::key(SDL_Keycode k) {
    cursor_ = {-1, -1};
    if (k == SDLK_F11) return act(Action::Fullscreen);
    if (k == SDLK_M) return act(Action::Mute);
    if (k == SDLK_F6) return reload();
    if (hidden_) { hidden_ = false; return; }
    if (k == SDLK_ESCAPE) {
        if (panel_ != Panel::None) open(Panel::None);
        else if (playback_.mode() != Mode::Manual) playback_.pause();
        else quit_ = true;
        return;
    }
    if (k == SDLK_H) return open(panel_ == Panel::History ? Panel::None : Panel::History);
    if (k == SDLK_F5) return save(0);
    if (k == SDLK_F9) return load(0);
    if (panel_ == Panel::History) {
        if (k == SDLK_UP || k == SDLK_PAGEUP) wheel(1);
        else if (k == SDLK_DOWN || k == SDLK_PAGEDOWN) wheel(-1);
        else if (k == SDLK_RETURN || k == SDLK_SPACE) open(Panel::None);
        return;
    }
    const int n = optionCount();
    if (n > 0) {
        if (k >= SDLK_1 && k <= SDLK_5) return act(Action::Select, int(k - SDLK_1));
        if (k == SDLK_UP || k == SDLK_DOWN) {
            selected_ = (selected_ + (k == SDLK_UP ? n - 1 : 1)) % n;
            return;
        }
        if (k == SDLK_RETURN || k == SDLK_SPACE) return act(Action::Select, selected_);
    }
    if (panel_ != Panel::None) return;
    if (k == SDLK_TAB) act(Action::Hide);
    else if (k == SDLK_A) act(Action::Auto);
    else if (k == SDLK_S) act(Action::Skip);
    else if (k == SDLK_PAGEUP) act(Action::History);
    else if (k == SDLK_RETURN || k == SDLK_SPACE) {
        if (playback_.mode() != Mode::Manual) playback_.pause();
        else if (story_.current().terminal() && revealed()) act(Action::Restart);
        else proceed();
    }
}

void Game::pointer(Point2D p, bool click) {
    cursor_ = p;
    if (!Rect2D{0, 0, 1280, 720}.contains(p)) return;
    if (hidden_) { if (click) hidden_ = false; return; }
    for (const auto& b : buttons()) {
        if (!b.area.contains(p)) continue;
        if (b.action == Action::Select) selected_ = b.index;
        if (click) act(b.action, b.index);
        return;
    }
    if (click && panel_ == Panel::None) {
        if (playback_.mode() != Mode::Manual) playback_.pause();
        else proceed();
    }
}

void Game::wheel(int steps) {
    if (hidden_ || steps == 0) return;
    if (panel_ == Panel::None && steps > 0) { open(Panel::History); return; }
    if (panel_ != Panel::History) return;
    if (steps > 0 && scroll_ + 4 < story_.history().size()) ++scroll_;
    if (steps < 0 && scroll_) --scroll_;
}

} // namespace tide
