#include "Runtime/Logic.hpp"
#include "Core/File.hpp"
#include <chrono>
#include <iostream>

namespace fs=std::filesystem;
using namespace be;
namespace {
void check(bool b,const char* m){if(!b) throw std::runtime_error(m);}
struct Folder {
    fs::path path=fs::temp_directory_path()/("logic-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ~Folder(){std::error_code ec;fs::remove_all(path,ec);}
};
}
int main(int argc,char** argv) try {
    check(argc==4,"Missing test assets");
    Folder tmp;
    fs::create_directories(tmp.path);
    auto script=tmp.path/"rules.be",module=tmp.path/fromUtf8(argv[1]).filename();
    fs::copy_file(fromUtf8(argv[1]),module);
    fs::copy_file(fromUtf8(argv[2]),script);
    play::Logic logic(script,module);
    check(logic.poll() && !logic.poll(),"Initial load");
    auto first=logic.dispatch("take",1);
    check(first.size()==1 && first[0].name=="award" && first[0].value==10,"Plugin callback");
    check(logic.dispatch("take",1).at(0).name=="investigate","Script condition");
    writeFileReplacing(script,"on take\nset loot NaN\nend\n");
    check(!logic.poll() && !logic.error().empty() && logic.revision()==1,"Bad script");
    logic.dispatch("take",1);
    check(logic.get("loot")==3 && logic.get("score")==30,"Retain code");
    writeFileReplacing(script,"on take\n add loot 7\nend\n");
    writeFileReplacing(module,"unfinished build");
    check(!logic.poll() && !logic.error().empty() && logic.revision()==1,"Partial build");
    logic.dispatch("take",1);
    check(logic.get("loot")==4 && logic.get("score")==40,"Retain native");
    fs::copy_file(fromUtf8(argv[3]),module,fs::copy_options::overwrite_existing);
    check(logic.poll() && logic.revision()==2,"Reload");
    logic.dispatch("take",1);
    check(logic.get("loot")==11 && logic.get("score")==70,"State continuity");
    logic.compile("on bad\nset loot 5\nclamp loot 9 1\nend");
    bool failed=false;
    try {logic.dispatch("bad");}catch(const std::exception&){failed=true;}
    check(failed && logic.get("loot")==11,"Event rollback");
    auto vars=logic.variables();
    play::Logic other;
    other.restore(vars);
    check(other.get("loot")==11,"Restored");
    return 0;
} catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
