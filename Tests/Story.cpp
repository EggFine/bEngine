#include "Core/Utf8.hpp"
#include "Modules/VisualNovel/Playback.hpp"
#include <cstdio>
#include <stdexcept>

namespace {
using be::vn::Story;

void check(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

template<class F> void reject(F run) {
    try { run(); } catch (const std::runtime_error&) { return; }
    throw std::runtime_error("Invalid input accepted");
}

constexpr auto source = R"(story test
# Blank lines and comments are ignored.
[home]
bg day
left cat
music breeze
| 海边🌊

[fork]
voice hello
许夏 | 往哪儿走？
? 进站 -> station
? 回家 -> home

[station]
left -
right dog
sound bell
bg night
| 进站
-> last

[unused]
| 未到达
end

[last]
music -
| 晚安
end
)";

void testPlayback() {
    using namespace be::vn;
    auto s = Story::parse(source);
    Playback clock({10, 1, .1f, .2f});
    clock.enter(s.current());
    clock.toggle(Mode::Auto);
    check(!clock.tick(.2f) && clock.visible() == 2 && !clock.revealed(), "Typing");
    check(!clock.tick(.2f) && clock.visible() == 3 && clock.revealed(), "Typing complete");
    check(!clock.tick(2.f, true) && clock.tick(.1f, false), "Auto waits for voice");
    clock.toggle(Mode::Skip);
    check(!clock.tick(.1f) && clock.tick(.15f), "Skip interval");
    s.advance();
    clock.enter(s.current());
    check(clock.revealed() && !clock.tick(60) && clock.mode() == Mode::Manual, "Choice gate");
    s.restart();
    clock.enter(s.current(), true);
    check(clock.revealed() && !clock.tick(60), "Restore");
}

void testRoute() {
    auto s = Story::parse("\xef\xbb\xbf" + std::string(source));
    check(be::utf8::count(s.current().text) == 3, "UTF-8 character count");
    check(!s.choose(0) && s.advance() && !s.advance() && !s.choose(2), "Choice gate");
    check(s.current().voice == "hello" && s.stage().portraits[0] == "cat", "Inheritance");
    check(s.choose(1) && s.advance(), "Cycle");
    const auto fork = s.snapshot();
    check(s.choose(0) && s.current().voice.empty() && s.current().sound == "bell", "One-shot cues");
    check(s.stage().background == "night" && s.stage().portraits[0].empty() &&
          s.stage().portraits[2] == "dog" && s.stage().music == "breeze", "Scene change");
    check(s.advance() && s.current().id == "last" && s.current().terminal() &&
          s.stage().music.empty() && !s.advance() && s.history().size() == 6, "End");
    const auto end = s.snapshot();
    s.restart();
    check(s.history().size() == 1 && s.stage().portraits[2].empty(), "Restart");
    s.restore(end);
    check(s.snapshot() == end && s.stage().background == "night", "Save round trip");

    auto changed = std::string(source);
    changed.replace(changed.find("往哪儿走"), std::string("往哪儿走").size(), "去哪");
    auto edited = Story::parse(changed);
    edited.restore(fork);
    check(edited.current().text == "去哪？" && edited.stage().music == "breeze", "Script reload");
    for (auto bad : {"", "bVN1 test 2 home", "bVN1 test 2 home last", "bVN2 test 1 home",
                     "bVN1 test 1 last", "bVN1 test 1 home extra", "bVN1 other 1 home",
                     "bVN1 test 1 gone", "bVN1 test -1 home", "bVN1 test 0"}) {
        reject([&] { edited.restore(bad); });
        check(edited.snapshot() == fork && edited.stage().background == "day", "Partial restore");
    }
}
} // namespace

int main() {
    try {
        testRoute();
        testPlayback();
        check(Story::parse("story a\r\n[p]\r\n| hello\r\n").current().text == "hello", "CRLF");
        for (auto bad : {"", "[p]\n| missing", "story a\n[p]", "story a\n[p]\n| a\n[p]\n| b",
                         "story a\n[p]\n| a\n? yes -> b", "story a\n[p]\n| a\n-> b",
                         "story a\n[p]\nbg ../escape\n| a", "story a\n[p]\n| a\n| b",
                         "story a\n[p]\n| a\n? yes -> p\nend", "story a\n[p]\n| \xff",
                         "story a\n[p]\n| \xe0\x80\x80", "story a\n[p]\n| \xed\xa0\x80",
                         "story a\n[p]\n| \xf4\x90\x80\x80", "story a\n[p]\n| \xe4\xb8"})
            reject([&] { Story::parse(bad); });
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
    return 0;
}
