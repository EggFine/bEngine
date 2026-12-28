#include "WallView.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>


namespace {
using namespace be::play;
constexpr int width=960,height=540,top=44,bottom=62;
constexpr be::Extent resolution{768,432};
constexpr std::string_view scenarios[]{"impact","supports","knockdown","sandbox","fatigue","cascade","room","pressure","budget"};

struct Player {
    int scene{};
    double cursor=1;
    bool paused{},slow{};
    WallTrace trace;
    unsigned step() const{return unsigned(cursor);}
    void start(int which){
        scene=which;
        auto trial=wallCase(scenarios[which==3?0:which]);
        if(which==3){trial.hits.clear();trial.projectile=false;trial.steps=600;}
        trace=runWall(trial);
        cursor=1;
        paused=scene==3;
    }
    void lift(){
        if(scene!=7||trace.trial.liftStep||step()<trace.blocked)return;
        auto plan=trace.trial;
        plan.liftStep=step()+1;
        plan.steps=std::max(plan.steps,plan.liftStep+340);
        trace=runWall(plan);
        paused=false;
    }
    void material(){
        if(scene!=3)return;
        auto plan=trace.trial;
        plan.wall.preset(be::physics::WallMaterial((int(plan.wall.material)+1)%3));
        trace=runWall(plan);
    }
    void seek(double position){
        cursor=std::clamp(position,1.,double(trace.trial.steps));
        paused=true;
    }
    void hit(float x,float y,bool light){
        if(scene!=3||step()==trace.trial.steps)return;
        auto plan=trace.trial;
        const auto cell=pickCell(plan.wall,{x/width,(y-top)/height});
        if(!cell||!trace.frames[step()-1].pieces[*cell].attached)return;
        // Branch at the displayed step when the user rewinds and fires.
        std::erase_if(plan.hits,[&](const auto& h){return h.step>step();});
        if(plan.hits.size()>=128)return;
        plan.hits.push_back({step()+1,plan.wall.cellCentre(*cell),{0,0,light?(plan.wall.fatigue.rate>0?80.f:55.f):160.f}});
        trace=runWall(plan);
        ++cursor;
        paused=false;
    }
    void draw(SDL_Renderer* r,SDL_Texture* texture) const{
        const auto& f=trace.frames[step()-1];
        const auto pixels=drawWall(trace,step(),resolution);
        if(!SDL_UpdateTexture(texture,nullptr,pixels.data(),resolution.width*4))throw std::runtime_error(SDL_GetError());
        SDL_SetRenderDrawColor(r,20,36,53,255);
        SDL_RenderClear(r);
        SDL_FRect target{0,top,width,height};
        SDL_RenderTexture(r,texture,nullptr,&target);
        SDL_SetRenderDrawColor(r,243,247,250,255);
        const char* reasons[]{"","PINNED","NO CLEARANCE","NO FOOTING","NO HANDHOLD","HIT","UNSETTLED"};
        const char* phases[]{"","WAITING","ROLLING","BRACING","RISING","STANDING"};
        const auto status=f.rise.reason!=be::physics::RiseBlock::None?reasons[int(f.rise.reason)]:
                          f.rise.phase!=be::physics::RisePhase::None?phases[int(f.rise.phase)]:f.rising?"RISING":f.resting?"RESTING":f.released?"FALLING":f.idle?"STANDING":"";
        SDL_RenderDebugTextFormat(r,24,18,"bEngine    /    %s     %03u / %03u     %s    %s",scenarios[scene].data(),
                                  step(),trace.trial.steps,paused?"PAUSED":slow?"0.25x":"1.00x",status);
        SDL_RenderDebugTextFormat(r,594,18,"ANCHORS %u    ATTACHED %02u   LOOSE GROUPS %02u",
                                  f.anchors,f.supported,unsigned(f.debris.size()));
        SDL_RenderDebugText(r,24,top+height+20,
            "1 Impact  2 Supports  3 Knockdown  4 Sandbox  5 Fatigue  6 Cascade  7 Room  8 Rescue  9 Budget   Space Pause  R Reset");
        SDL_SetRenderDrawColor(r,82,212,202,255);
        SDL_FRect progress{0,top+height,width*float(cursor/trace.trial.steps),5};
        SDL_RenderFillRect(r,&progress);
        const char* presets[]{"Classic","Brick","Wood"};
        if(scene==3)SDL_RenderDebugTextFormat(r,24,top+height+40,
            "M Material [%s]   Left Strong hit   Right Tap   Damaged seams %zu   Arrows Step   S Slow",
            presets[int(trace.trial.wall.material)],f.damage.size());
        else if(scene==7&&!trace.trial.liftStep)SDL_RenderDebugText(r,24,top+height+40,
            "E Lift the beam once pinned     Drag to rewind     Arrows Step     S Slow");
        else SDL_RenderDebugTextFormat(r,24,top+height+40,
            "Damaged seams %zu    Waiting splits %zu    Blocker %llu    Drag to seek    Arrows Step    S Slow",
            f.damage.size(),f.pending.size(),static_cast<unsigned long long>(f.rise.tag));
        SDL_RenderPresent(r);
    }
};
int show(bool smoke){
    if(!SDL_Init(SDL_INIT_VIDEO))throw std::runtime_error(SDL_GetError());
    struct Quit {~Quit(){SDL_Quit();}} quit;
    std::unique_ptr<SDL_Window,decltype(&SDL_DestroyWindow)> window(
        SDL_CreateWindow("bEngine | Destruction",width,top+height+bottom,smoke?SDL_WINDOW_HIDDEN:SDL_WINDOW_RESIZABLE),
        SDL_DestroyWindow);
    if(!window)throw std::runtime_error(SDL_GetError());
    std::unique_ptr<SDL_Renderer,decltype(&SDL_DestroyRenderer)> renderer(SDL_CreateRenderer(window.get(),nullptr),SDL_DestroyRenderer);
    auto* r=renderer.get();
    if(!r||!SDL_SetRenderLogicalPresentation(r,width,top+height+bottom,SDL_LOGICAL_PRESENTATION_LETTERBOX))
        throw std::runtime_error(SDL_GetError());
    std::unique_ptr<SDL_Texture,decltype(&SDL_DestroyTexture)> texture(
        SDL_CreateTexture(r,SDL_PIXELFORMAT_RGBA32,SDL_TEXTUREACCESS_STREAMING,resolution.width,resolution.height),SDL_DestroyTexture);
    if(!texture)throw std::runtime_error(SDL_GetError());
    Player p;
    if(smoke){
        p.start(3);
        p.hit(width/2,top+height/2,false);
        if(p.trace.events.size()!=1||p.trace.events.front().step!=2||p.trace.frames[1].supported!=47)
            throw std::runtime_error("Mouse impact failed");
        p.seek(24);
        p.draw(r,texture.get());
        p.seek(1);
        p.hit(width/2,top+height/2,true);
        if(!p.trace.events.empty())throw std::runtime_error("Rewind failed");
        p.material();
        p.hit(width/2,top+height/2,true);
        if(p.trace.frames[2].damage.empty())throw std::runtime_error("Material selection failed");
        p.start(7);
        p.seek(270);
        p.lift();
        if(!p.trace.stood)throw std::runtime_error("Interactive lift failed");
        p.draw(r,texture.get());
        return 0;
    }
    p.start(6);
    bool dragging=false;
    auto last=SDL_GetTicksNS();
    for(;;){
        bool redraw=!p.paused;
        SDL_Event e;
        while(SDL_PollEvent(&e)){
            SDL_ConvertEventToRenderCoordinates(r,&e);
            redraw=true;
            if(e.type==SDL_EVENT_QUIT)return 0;
            if(e.type==SDL_EVENT_KEY_DOWN){
                const auto k=e.key.key;
                if(k==SDLK_ESCAPE)return 0;
                if(k==SDLK_LEFT||k==SDLK_RIGHT)p.seek(p.step()+(k==SDLK_LEFT?-1.:1.));
                if(e.key.repeat)continue;
                if(k>=SDLK_1&&k<=SDLK_9)p.start(int(k-SDLK_1));
                if(k==SDLK_E)p.lift();
                if(k==SDLK_M)p.material();
                if(k==SDLK_R)p.start(p.scene);
                if(k==SDLK_S)p.slow=!p.slow;
                if(k==SDLK_SPACE){
                    if(p.step()==p.trace.trial.steps)p.cursor=1;
                    p.paused=!p.paused;
                }
            }
            if(e.type==SDL_EVENT_MOUSE_BUTTON_DOWN){
                dragging=std::abs(e.button.y-(top+height))<12;
                if(dragging)p.seek(e.button.x/width*p.trace.trial.steps);
                else p.hit(e.button.x,e.button.y,e.button.button==SDL_BUTTON_RIGHT);
            }
            if(e.type==SDL_EVENT_MOUSE_BUTTON_UP)dragging=false;
            if(dragging&&e.type==SDL_EVENT_MOUSE_MOTION)p.seek(e.motion.x/width*p.trace.trial.steps);
        }
        if(redraw)p.draw(r,texture.get());
        else SDL_Delay(10);
        const auto now=SDL_GetTicksNS();
        if(!p.paused){
            if(p.step()==p.trace.trial.steps)p.paused=true;
            p.cursor=std::min(double(p.trace.trial.steps),p.cursor+std::min(.1,double(now-last)*1.e-9)*(p.slow?15:60));
        }
        last=now;
    }
}
} // namespace

// The optional PNG uses the same step
// numbering and view as wall_observe, without starting an MCP server.
int main(int argc,char** argv) try {
    using namespace be::play;
    if(argc==1||(argc==2&&std::string_view(argv[1])=="--smoke-test"))return show(argc==2);
    if(argc!=2&&argc!=4){
        std::cerr<<"Usage: bEngineDestruction impact|supports|knockdown|fatigue|cascade|room|pressure|budget|determinism [step out.png]\n"
                    "       Use all instead of a step and a directory for an entire sequence.\n";
        return 2;
    }
    const auto trace=runWall(wallCase(argv[1]));
    if(auto why=checkWall(argv[1],trace);!why.empty())throw std::runtime_error(why);
    for(const auto& e:trace.events){
        std::cout<<"step "<<e.step<<"   damaged "<<e.damaged.size()<<"   broken "<<e.broken.size()<<"   anchors "<<e.anchors
                 <<"   attached "<<e.supported<<"   detached";
        for(const auto& g:e.detached)std::cout<<" ["<<g.front()<<" + "<<g.size()-1<<"]";
        for(auto tag:e.released)std::cout<<"   released "<<tag;
        if(e.deferred)std::cout<<"   deferred "<<e.error;
        std::cout<<'\n';
    }
    if(trace.knocked)std::cout<<"knocked down "<<trace.knocked<<"   blocked "<<trace.blocked
                              <<"   cleared "<<trace.cleared<<"   retry "<<trace.restarted<<"   standing "<<trace.stood<<'\n';
    if(argc==2)return 0;
    const auto save=[&](unsigned step,const std::filesystem::path& path){
        constexpr int width=960,height=540;
        auto bytes=drawWall(trace,step,{width,height});
        std::unique_ptr<SDL_Surface,decltype(&SDL_DestroySurface)> surface(
            SDL_CreateSurfaceFrom(width,height,SDL_PIXELFORMAT_RGBA32,bytes.data(),width*4),SDL_DestroySurface);
        auto file=path.u8string();
        if(!surface||!SDL_SavePNG(surface.get(),reinterpret_cast<const char*>(file.c_str())))
            throw std::runtime_error(SDL_GetError());
    };
    const std::string_view arg=argv[2];
    if(arg=="all"){
        std::filesystem::create_directories(argv[3]);
        for(const auto& f:trace.frames)
            save(f.step,std::filesystem::path(argv[3])/(std::to_string(f.step)+".png"));
    }else{
        unsigned frame{};
        const auto end=arg.data()+arg.size();
        const auto parsed=std::from_chars(arg.data(),end,frame);
        if(parsed.ec!=std::errc{}||parsed.ptr!=end)throw std::invalid_argument("Expected a frame number");
        save(frame,argv[3]);
    }
    return 0;
} catch(const std::exception& e) { std::cerr<<e.what()<<'\n';return 1; }
