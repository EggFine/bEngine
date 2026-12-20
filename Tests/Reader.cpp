#include "Modules/VisualNovel/Reader.hpp"
#include "Core/File.hpp"
#include <chrono>
#include <cstdio>
#include <stdexcept>

namespace {
using namespace be::vn;
namespace fs = std::filesystem;
void check(bool x, const char* msg) { if (!x) throw std::runtime_error(msg); }

constexpr auto script = R"(story demo
[first]
chapter 台阶
date 春天
viewpoint 访客
bg steps
camera 1.2 0.4 0.5
| 这儿有人吗？
[second]
牧人 | 我在。
[gate]
| 走哪边？
? 上山 -> north
? 下山 -> south
[north]
date 夏天
viewpoint 牧人
bg hill
right sheep
camera 1 0 0
| 山上有一棵树。
-> done
[south]
chapter 溪水
viewpoint -
bg stream
| 溪水很凉。
[done]
| 再会。
end
)";
struct Temp {
    fs::path root;
    Temp() {
        auto id = std::chrono::steady_clock::now().time_since_epoch().count();
        root = fs::temp_directory_path() / ("bEngine-reader-" + std::to_string(id));
        check(fs::create_directory(root), "Create profile");
    }
    ~Temp() {
        std::error_code ec;
        for (auto name : {"auto.sav","slot1.sav","slot2.sav","demo.read"})
            fs::remove(root/name,ec);
        fs::remove(root,ec);
    }
};
void testReader() {
    Temp tmp;
    ReaderOptions cfg;
    cfg.profile = tmp.root;
    cfg.manualSlots = 2;
    cfg.legacy.push_back({"preview",{"first","gate"}});
    {
        Reader reader(Story::parse(script),cfg);
        check(reader.inspect(0).state==SlotState::Empty, "Construction overwrote autosave");
        reader.restart();
        check(!reader.canSkip() && !reader.toggle(Mode::Skip), "Skip crossed unread text");
        check(reader.logSize()==0 && !reader.rewind(0), "Log revealed incomplete line");
        check(!reader.save(0) && !reader.save(3), "Unexpected manual slot");
        check(reader.advance()==AdvanceResult::Revealed, "Manual reveal");
        check(reader.save(1), "Manual save");
        check(reader.advance()==AdvanceResult::Advanced && reader.logSize()==1, "Entry timing");
        check(reader.log(0,100).front().stage.camera->zoom==1.2f, "Historical camera");
    }
    Reader r(Story::parse(script),cfg);
    check(r.inspect(0).speaker=="牧人" && r.inspect(1).stage.date=="春天", "Saved metadata");
    r.restart();
    check(r.canSkip() && r.toggle(Mode::Skip), "Read flag lost on relaunch");
    check(r.tick(.5f) && r.story().current().id=="second", "Skip did not advance");
    check(!r.playback().revealed() && r.playback().mode()==Mode::Manual, "Skip revealed next new line");
    check(r.toggle(Mode::Auto), "Auto start");
    r.tick(.01f,false,0);
    check(r.playback().revealed() && !r.tick(4,true), "Ignored voice completion");
    check(r.tick(.2f) && r.story().current().id=="gate", "Auto pacing");
    check(r.playback().mode()==Mode::Manual && !r.tick(30) && !r.choose(1), "Auto bypassed choice");
    check(r.advance()==AdvanceResult::AwaitingChoice && r.save(2), "Choice checkpoint");
    check(!r.choose(2) && r.choose(0) && !r.choose(1), "Choice selection");
    check(r.story().stage().viewpoint=="牧人" && r.log(2,1)[0].chosen=="上山", "Choice log");
    r.tick(10);
    check(r.rewind(2) && r.choosing() && r.logSize()==3 && r.log(2,1)[0].chosen.empty(), "Rewind leaked choice");
    check(r.story().stage().camera->zoom==1.2f && r.story().stage().date=="春天", "Rewind stage");
    check(r.choose(1) && !r.previouslyRead() && r.story().stage().portraits[2].empty(), "Alternate route leak");
    check(r.story().stage().viewpoint.empty() && r.log(2,1)[0].chosen=="下山", "Stale POV or choice");
    r.advance();
    check(r.advance()==AdvanceResult::Advanced, "Advance to end");
    r.tick(2);
    check(!r.toggle(Mode::Auto) && !r.toggle(Mode::Skip) && r.advance()==AdvanceResult::Finished, "End gate");
    check(r.load(2) && r.choosing() && r.choose(0) && r.previouslyRead(), "Restore branch point");
    check(r.load(1) && r.story().history().size()==1, "Old slot includes later content");
    auto before = r.story().snapshot();
    be::writeFileReplacing(tmp.root/"slot2.sav","bVN1 preview 2 south gate\n");
    check(!r.load(2) && r.inspect(2).state==SlotState::Invalid && before==r.story().snapshot(), "Forged legacy route");
    be::writeFileReplacing(tmp.root/"slot2.sav","bVN1 preview 2 first gate\n");
    check(r.inspect(2).migrated && r.load(2) && r.choosing() && r.story().history().size()==3, "Legacy route");
    check(be::readFile(tmp.root/"slot2.sav",1024)=="bVN1 preview 2 first gate\n","Legacy slot was overwritten");
    auto changed = std::string(script);
    changed.replace(changed.find("这儿"),std::string("这儿").size(),"那里");
    Reader edit(Story::parse(changed),cfg);
    check(!edit.previouslyRead(), "Rewritten dialogue treated as read");
    Reader guest(Story::parse(script));
    check(!guest.previouslyRead() && guest.save(2) && guest.load(2), "Guest isolation");
    Reader same(Story::parse("story x\n[fork]\n| hi\n? Red -> end\n? Blue -> end\n[end]\n| bye"));
    same.advance(); same.advance();
    check(same.choose(1) && same.save(1) && same.rewind(0) && same.choose(0), "Shared destination");
    check(same.story().choiceAt(0)=="Red" && same.load(1) && same.log(0,1)[0].chosen=="Blue",
          "Converging branches lost the actual selection");
    for (auto cue : {"camera .5 0 0","camera 1 0 1.1","camera 2 .5 .5 junk","date a\ndate b"}) {
        bool failed=false;
        try { Story::parse(std::string("story test\n[x]\n")+cue+"\n| line\n"); }
        catch(const std::runtime_error&) {failed=true;}
        check(failed,"Invalid stage cue accepted");
    }
}
}
int main() {
    try { testReader(); return 0; }
    catch(const std::exception& e) { std::fprintf(stderr,"%s\n",e.what()); return 1; }
}
