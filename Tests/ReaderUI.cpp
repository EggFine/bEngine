#include "Modules/VisualNovel/ReaderUI.hpp"
#include "Platform/Paths.hpp"
#include <SDL3/SDL_main.h>
#include <cstdio>
#include <stdexcept>

namespace {
using namespace be::vn;
void check(bool value, const char* reason) {
    if (!value) throw std::runtime_error(reason);
}
constexpr auto source=R"(story voyage
[one]
chapter 灯塔
date 夏
viewpoint 旅人
bg coast
left xia
camera 1.1 .2 .5
| 有人吗？
[two]
turn 推开门
旅人 | 外面在下雨。
[gate]
bg dusk
left smile
sound bell
| 选一条小路。
? 一 -> one
? 二 -> two
? 三 -> three
? 四 -> four
? 五 -> five
? 六 -> six
[three]
| 三
end
[four]
| 四
end
[five]
| 五
end
[six]
left -
| 六
end
)";
void exercise() {
    be::VideoSystem video;
    be::Window window("Reader test",{1024,768});
    be::Renderer2D renderer(window,readerCanvas);
    be::AudioPlayer audio;
    auto assets=be::basePath()/"Tide";
    renderer.setFont(assets/"Tide.ttf");
    ReaderOptions config;
    config.manualSlots=6;
    ReaderUI ui(renderer,audio,Story::parse(source),config,assets);
    auto render=[&]{
        renderer.begin(); ui.draw(); renderer.present();
    };
    using enum Command;
    ui.start();
    ui.command(History); render();
    check(!ui.reader().logSize(),"Unrevealed text in backlog");
    ui.command(Back);
    ui.command(Auto); ui.tick(5); ui.tick(5); ui.tick(5);
    check(ui.reader().story().current().id=="two" && ui.reader().playback().mode()==Mode::Manual,
          "Manual turn didn't stop auto");
    ui.command(Next); ui.tick(3); ui.command(Next);
    check(ui.reader().choosing(),"Missing choice");
    for (int i=0;i<5;++i) ui.command(Down);
    render();
    check(ui.selected()==5,"Scrolled option");
    ui.command(Save);
    for (int i=1;i<6;++i) ui.command(Down);
    render(); ui.command(Next);
    check(ui.reader().inspect(6).state==SlotState::Available,"Sixth slot");
    check(ui.selected()==5,"Lost focus on returning from save");
    ui.command(Next); ui.tick(2);
    check(ui.reader().story().current().id=="six","Scrolled option activation");
    ui.command(Load);
    for (int i=0;i<6;++i) ui.command(Down);
    render(); ui.command(Next);
    check(ui.reader().choosing(),"Reopen choice");
    ui.command(Choose,2);
    ui.tick(4);
    ui.command(History); render();
    check(ui.reader().log(2,1).at(0).chosen=="三","Wrong line in backlog");
    ui.command(Back); ui.command(RetryChoice);
    check(ui.confirming(),"Missing rewind confirmation");
    render(); ui.command(Right); ui.command(Next);
    check(ui.reader().choosing() && ui.reader().story().history().size()==3,"Return to gate");
    ui.command(Choose,0); ui.command(Skip);
    ui.tick(.25f);
    check(ui.reader().story().current().id=="two" && ui.reader().playback().mode()==Mode::Manual,
          "Skip crossed a manual turn");
    ui.command(Back); ui.command(Right); ui.command(Next);
    check(ui.takeRequest()==Request::Title,"Host title request");
    // Immersive layout is opt-in, and hiding controls must never affect the route.
    ui.configure({.motion=false, .textSize=38, .immersive=true});
    ui.start();
    ui.tick(4); render();
    check(!ui.toolbarVisible(),"Toolbar visible when idle");
    ui.pointer({493,845},true);
    check(ui.toolbarVisible() && ui.screen()==Screen::Dialogue,"Invisible control activated");
    ui.pointer({493,845},false);
    check(ui.selected()!=0,"Hover selection");
    ui.tick(4);
    check(!ui.toolbarVisible() && ui.selected()==0,"Timed out with toolbar focus");
    ui.command(Next);
    check(ui.reader().story().current().id=="two","Confirmation activated a hidden control");
    ui.command(Right); ui.tick(4);
    check(ui.toolbarVisible(),"Focused toolbar timed out");
    ui.focusLost(true); ui.focusLost(false);
    check(!ui.toolbarVisible() && ui.selected()==0,"Lost focus retained a control");
    ui.pointer({490,845},false); ui.pointer({112,400},false);
    check(!ui.toolbarVisible(),"Reduced motion must collapse immediately");
    ui.tick(4); ui.command(Next); ui.tick(4); ui.command(Next);
    ui.command(Down); ui.tick(4); render();
    check(ui.selected()==1 && !ui.toolbarVisible() && ui.reader().choosing(),"Choice hidden with toolbar");
    for (int i=0;i<5;++i) ui.command(Down);
    check(ui.toolbarVisible(),"Missing toolbar below scrolled options");
    ui.command(Back); render();
    check(ui.selected()==5 && !ui.toolbarVisible(),"Dismissing toolbar lost scrolled choice");
    ui.pointer({493,845},false); ui.tick(4);
    check(ui.selected()==5 && !ui.toolbarVisible(),"Hover changed choice after timeout");
    for (int i=0;i<4;++i) ui.command(Up);
    ui.command(Next);
    check(ui.reader().story().current().id=="two","Controller choice in immersive mode");
}
}

int main(int,char**) {
    try { exercise(); return 0; }
    catch(const std::exception& e) { std::fprintf(stderr,"%s\n",e.what()); return 1; }
}
