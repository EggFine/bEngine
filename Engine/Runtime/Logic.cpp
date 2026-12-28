#include "Runtime/Logic.hpp"
#include "Runtime/Plugin.h"
#include "Core/File.hpp"
#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
#include <SDL3/SDL.h>
#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <sstream>
#include <stdexcept>

namespace be::play {
namespace {
namespace fs=std::filesystem;
bool identifier(std::string_view s) {
    return !s.empty() && s.size()<=64 && std::ranges::all_of(s,[](char c){
        return (c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') || c=='_' || c=='.';
    });
}
void check(bool ok,std::string message) { if(!ok) throw std::runtime_error(std::move(message)); }
struct Frame {
    Variables vars;
    std::vector<Signal> signals;
    bool failed{};
    void set(std::string_view k,double v) {
        check(identifier(k) && std::isfinite(v),"Invalid logic variable");
        vars[std::string(k)]=v;
        check(vars.size()<=1024,"Logic variable budget exceeded");
    }
    void emit(std::string_view k,double v) {
        check(identifier(k) && std::isfinite(v) && signals.size()<256,"Invalid or excessive signals");
        signals.push_back({std::string(k),v});
    }
    double get(std::string_view k) const {
        auto it=vars.find(std::string(k));
        return it==vars.end()?0:it->second;
    }
};
struct Operand {
    std::string key;
    double literal{};
    explicit Operand(std::string_view s="0") {
        if(s.starts_with('$')) {
            key=s.substr(1);
            check(identifier(key),"Invalid reference");
        } else {
            auto [end,err]=std::from_chars(s.data(),s.data()+s.size(),literal);
            check(end==s.data()+s.size() && err==std::errc{} && std::isfinite(literal),"Invalid number");
        }
    }
    double read(const Frame& frame,double input) const {
        return key.empty()?literal:key=="value"?input:frame.get(key);
    }
};
enum class Code { Set, Add, Multiply, Clamp, Emit, Less, AtLeast, Equal };
struct Instruction {
    Code op;
    std::string key;
    Operand x,y;
    size_t jump{};
};
using Program=std::map<std::string,std::vector<Instruction>>;
Program parse(std::string_view source) {
    check(source.size()<=256*1024,"Logic file too large");
    std::istringstream in{std::string(source)};
    Program result;
    std::vector<size_t> blocks;
    std::string event,line;
    size_t count=0,lineNo=0;
    while(std::getline(in,line)) {
        ++lineNo;
        try {
            std::istringstream words(line.substr(0,line.find('#')));
            std::vector<std::string> t;
            for(std::string word;words>>word;) t.push_back(word);
            if(t.empty())continue;
            check(++count<=4096,"Instruction budget");
            auto& op=t[0];
            if(op=="on") {
                check(t.size()==2 && identifier(t[1]) && event.empty() && !result.contains(t[1]),"Expected a new event");
                event=t[1];
                result[event];
                continue;
            }
            check(!event.empty(),"Expected on");
            auto& list=result[event];
            if(op=="end") {
                check(t.size()==1,"Unexpected text");
                if(blocks.empty()) event.clear();
                else { list[blocks.back()].jump=list.size();blocks.pop_back(); }
                continue;
            }
            check(t.size()==(op=="if" || op=="clamp"?4u:3u) && identifier(t[1]),"Invalid arguments");
            if(op=="if") {
                check(blocks.size()<16 && (t[2]=="<" || t[2]==">=" || t[2]=="=="),"Invalid condition");
                blocks.push_back(list.size());
                list.push_back({t[2]=="<"?Code::Less:t[2]==">="?Code::AtLeast:Code::Equal,t[1],Operand(t[3]),Operand()});
            } else {
                check(op=="add" || op=="set" || op=="mul" || op=="emit" || op=="clamp","Unknown command");
                auto code=op=="add"?Code::Add:op=="set"?Code::Set:op=="mul"?Code::Multiply:op=="emit"?Code::Emit:Code::Clamp;
                list.push_back({code,t[1],Operand(t[2]),t.size()==4?Operand(t[3]):Operand()});
            }
        } catch(const std::exception& e) { throw std::runtime_error("Line "+std::to_string(lineNo)+": "+e.what()); }
    }
    check(event.empty() && !result.empty(),"Missing event or end");
    return result;
}
void execute(const Program& code,Frame& frame,const std::string& event,double input) {
    auto handler=code.find(event);
    if(handler==code.end()) return;
    auto& list=handler->second;
    for(size_t pc=0;pc<list.size();) {
        auto& i=list[pc++];
        auto v=frame.get(i.key),x=i.x.read(frame,input);
        switch(i.op) {
        case Code::Set:frame.set(i.key,x);break;
        case Code::Add:frame.set(i.key,v+x);break;
        case Code::Multiply:frame.set(i.key,v*x);break;
        case Code::Clamp: {
            auto hi=i.y.read(frame,input);
            check(hi>=x,"Inverted clamp");
            frame.set(i.key,std::clamp(v,x,hi));break;
        }
        case Code::Emit:frame.emit(i.key,x);break;
        case Code::Less:if(!(v<x)) pc=i.jump;break;
        case Code::AtLeast:if(!(v>=x)) pc=i.jump;break;
        case Code::Equal:if(v!=x) pc=i.jump;break;
        }
    }
}
struct Module {
    fs::path copy;
    SDL_SharedObject* handle{};
    const BE_Plugin* api{};
    ~Module() {
        if(handle) SDL_UnloadObject(handle);
        std::error_code ec;
        if(!copy.empty()) fs::remove(copy,ec);
    }
    void load(const fs::path& file,std::string_view bytes) {
        // Load a private copy to keep the build output replaceable on Windows.
        static std::atomic<unsigned> serial{};
        auto unique=std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())+"-"+std::to_string(++serial);
        copy=fs::temp_directory_path()/("bengine-logic-"+unique+file.extension().string());
        writeFileReplacing(copy,bytes);
        const auto path=pathText(copy);
#ifdef _WIN32
        // During a rebuild the DLL can be temporarily incomplete. Report
        // the loader error to the caller without a modal system dialog.
        DWORD previous{};
        const bool changed=SetThreadErrorMode(GetThreadErrorMode() | SEM_FAILCRITICALERRORS, &previous)!=0;
#endif
        handle=SDL_LoadObject(path.c_str());
#ifdef _WIN32
        if(changed) SetThreadErrorMode(previous,nullptr);
#endif
        if(!handle) throw std::runtime_error(SDL_GetError());
        auto query=reinterpret_cast<BE_Query>(SDL_LoadFunction(handle,"bengine_plugin"));
        check(query!=nullptr,"Missing bengine_plugin");
        api=query();
        check(api && api->abi==BE_LOGIC_ABI && api->dispatch,"Incompatible plugin ABI");
    }
    void call(Frame& f,const std::string& name,double value) const {
        BE_Context ctx{BE_LOGIC_ABI,&f,
            [](void* p,const char* k) {
                auto& frame=*static_cast<Frame*>(p);
                try { if(k && identifier(k)) return frame.get(k); }catch(...) {}
                frame.failed=true;return 0.;
            },
            [](void* p,const char* k,double v) {
                auto& frame=*static_cast<Frame*>(p);
                try { if(k){frame.set(k,v);return 1;} }catch(...) {}
                frame.failed=true;return 0;
            },
            [](void* p,const char* k,double v) {
                auto& frame=*static_cast<Frame*>(p);
                try { if(k){frame.emit(k,v);return 1;} }catch(...) {}
                frame.failed=true;return 0;
            }};
        check(api->dispatch(&ctx,name.c_str(),value) && !f.failed,"Plugin rejected event");
    }
};
}
struct Logic::Impl {
    fs::path file,lib;
    std::string previous,previousLib,error;
    size_t revision{};
    Variables variables;
    Program code;
    std::unique_ptr<Module> plugin;
};
Logic::Logic(fs::path path,fs::path native):impl_(std::make_unique<Impl>()) {
    impl_->file=std::move(path);impl_->lib=std::move(native);
}
Logic::~Logic()=default;
bool Logic::poll() {
    auto& m=*impl_;
    try {
        if(m.file.empty() && m.lib.empty()) return false;
        auto source=m.file.empty()?std::string{}:readFile(m.file,256*1024);
        auto binary=m.lib.empty()?std::string{}:readFile(m.lib,32u<<20);
        if(m.revision && source==m.previous && binary==m.previousLib) {m.error.clear();return false;}
        auto next=m.file.empty()?m.code:parse(source);
        std::unique_ptr<Module> replacement;
        if(!m.lib.empty() && (!m.plugin || binary!=m.previousLib)) {
            replacement=std::make_unique<Module>();
            replacement->load(m.lib,binary);
        }
        if(replacement) m.plugin=std::move(replacement);
        m.code=std::move(next);
        m.previous=std::move(source);m.previousLib=std::move(binary);
        ++m.revision;m.error.clear();return true;
    } catch(const std::exception& e) {m.error=e.what();return false;}
}
void Logic::compile(std::string_view source) {
    auto next=parse(source);
    impl_->code=std::move(next);
    impl_->previous=source;
    impl_->error.clear();
    ++impl_->revision;
}
std::vector<Signal> Logic::dispatch(std::string event,double value) {
    check(identifier(event) && std::isfinite(value),"Invalid event");
    Frame f{impl_->variables,{}};
    execute(impl_->code,f,event,value);
    if(impl_->plugin) impl_->plugin->call(f,event,value);
    impl_->variables=std::move(f.vars);
    return std::move(f.signals);
}
const Variables& Logic::variables() const {return impl_->variables;}
void Logic::restore(Variables v) {
    Frame f;
    for (auto& [k,x]:v) f.set(k,x);
    impl_->variables=std::move(v);
}
double Logic::get(const std::string& key,double fallback) const {
    auto it=variables().find(key);
    return it==variables().end()?fallback:it->second;
}
const std::string& Logic::error() const {return impl_->error;}
size_t Logic::revision() const {return impl_->revision;}
} // namespace be::play
