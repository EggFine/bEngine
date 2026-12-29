#include "Runtime/Actors.hpp"
#include "Runtime/Prefab.hpp"
#include "Core/File.hpp"
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <deque>
#include <iostream>
#include <sstream>
#include <iomanip>

namespace {
using namespace be;
using namespace be::play;
namespace fs=std::filesystem;
using Clock=std::chrono::steady_clock;
constexpr int Width=1200,Height=740,Left=208,Right=930;
constexpr uint32_t canvas=0x101820,panel=0x18232f,selected=0x27465a,white=0xf1f4f7,
                   accent=0x60dec3,muted=0x99b1c1,orange=0xf8b86b;
std::string number(float v) {
    std::ostringstream s;
    s<<std::fixed<<std::setprecision(2)<<v;
    return s.str();
}
struct Snapshot {
    Prefab model;
    int item=-1;
};
struct Editor {
    SDL_Renderer* r;
    fs::path path;
    AssetManager assets;
    Snapshot doc;
    std::deque<Snapshot> undo,redo;
    std::unique_ptr<PrefabPreview> preview;
    Profiler profile;
    std::vector<glm::mat4> matrices;
    struct Face {float depth;std::array<glm::vec2,4> v;glm::vec3 rgb;uint32_t stroke;};
    std::vector<Face> faces;
    std::optional<bool> modified;
    bool layoutDirty=true;
    glm::vec2 center{},dragStart{},panStart{};
    glm::vec3 before{};
    float zoom=60;
    int slider=-1,scroll{};
    bool dragging{},panning{},iso{},grid=true,debug=true;
    std::string message="Ready",saved;
    std::optional<std::string> disk;

    Editor(SDL_Renderer* renderer,fs::path file):r(renderer),path(std::move(file)) {
        if(fs::exists(path)) load();
        else {
            doc.model.materials={Surface{},Surface{"Ocean",{.13f,.57f,.66f},.33f,.37f}};
            box({0,1,0});
            part().body=int(physics::Motion::Free);
            undo.clear();
        }
    }
    Part& part() { return doc.model.parts.at(doc.item); }
    Surface& surface() { return doc.model.materials.at(part().material); }
    void cancel() { dragging=false; panning=false; slider=-1; }
    // Preserve exact text equality after undo and edits that cancel out.
    bool changed() {
        if (!modified) modified=doc.model.text()!=saved;
        return *modified;
    }
    void invalidate() {
        modified.reset();
        layoutDirty=true;
    }
    void mark() {
        invalidate();
        if(undo.size()>=64) undo.pop_front();
        undo.push_back(doc);
        redo.clear();
    }
    void history(bool back) {
        auto& source=back?undo:redo;
        if(source.empty()) return;
        (back?redo:undo).push_back(std::move(doc));
        doc=std::move(source.back());
        source.pop_back();
        invalidate();
    }
    void box(glm::vec3 p) {
        if(doc.model.parts.size()>=65536) return;
        mark();
        Part b;
        b.name="Box "+std::to_string(doc.model.parts.size()+1);
        b.transform.position=p;
        b.material=unsigned(doc.model.parts.size()%doc.model.materials.size());
        doc.item=int(doc.model.parts.size());
        doc.model.parts.push_back(b);
        scroll=std::max(0,doc.item-19);
    }
    void erase() {
        mark();
        std::vector<int> remap;
        remap.reserve(doc.model.parts.size());
        std::vector<Part> kept;
        kept.reserve(doc.model.parts.size()-1);
        for(auto& p:doc.model.parts) {
            if(int(remap.size())==doc.item || (p.parent>=0 && remap.at(p.parent)<0)) remap.push_back(-1);
            else {
                if (p.parent>=0) p.parent=remap[p.parent];
                remap.push_back(int(kept.size()));
                kept.push_back(std::move(p));
            }
        }
        doc.model.parts=std::move(kept);
        doc.item=int(doc.model.parts.size())-1;
    }
    std::optional<std::string> readDisk() const {
        if (!fs::exists(path)) return {};
        return readFile(path,32u<<20);
    }
    void save() {
        if (readDisk()!=disk) throw std::runtime_error("File changed externally. Press O to reload.");
        auto text=doc.model.text();
        writeFileReplacing(path,text);
        disk=text;
        saved=std::move(text);
        modified=false;
        message="Saved "+pathText(path.filename());
    }
    void reload(std::string bytes) {
        auto next=Prefab::parse(bytes);
        disk=std::move(bytes);
        if (!doc.model.materials.empty()) mark();
        doc.model=std::move(next);
        saved=doc.model.text();
        modified=false;
        layoutDirty=true;
        doc.item=doc.model.parts.empty()?-1:0;
        scroll=0;
        message="Loaded "+pathText(path.filename());
    }
    void load() { reload(readFile(path,32u<<20)); }
    void watch() {
        if (preview || dragging || panning || slider>=0) return;
        auto bytes=readDisk();
        if (bytes==disk) return;
        if (!bytes) { message="File removed externally";return; }
        if (changed()) {
            message="File changed externally. Press O to reload.";
            return;
        }
        reload(std::move(*bytes));
    }
    void layout() {
        if (!preview && !layoutDirty) return;
        matrices.clear();
        matrices.reserve(doc.model.parts.size());
        for(size_t i=0;i<doc.model.parts.size();++i) {
            auto& p=doc.model.parts[i];
            if (preview) matrices.push_back(preview->scene.worldMatrix(preview->nodes[i]));
            else matrices.push_back((p.parent<0?glm::mat4(1):matrices.at(p.parent))*p.transform.matrix());
        }
        layoutDirty=bool(preview);
    }
    void key(SDL_Keycode k) {
        cancel();
        if(k==SDLK_SPACE) {
            if (preview) preview.reset();
            else preview=std::make_unique<PrefabPreview>(doc.model,assets);
            return;
        }
        if(k==SDLK_F3) {debug=!debug;return;}
        if(k==SDLK_TAB) {iso=!iso;return;}
        if(k==SDLK_G) {grid=!grid;return;}
        if(k==SDLK_HOME) {zoom=60; center={};return;}
        if(preview) return;
        if(k==SDLK_S) save();
        else if(k==SDLK_O) load();
        else if(k==SDLK_Z || k==SDLK_Y) history(k==SDLK_Z);
        else if(k==SDLK_B) box({center.x,.5f,center.y});
        else if(doc.item>=0) {
            auto& p=part();
            if(k==SDLK_DELETE) erase();
            else if(k==SDLK_D && doc.model.parts.size()<65536) {
                mark();
                auto copy=p;
                copy.transform.position.x+=1;
                copy.name+=" copy";
                doc.item=int(doc.model.parts.size());
                doc.model.parts.push_back(copy);
            } else if (k==SDLK_R) {
                mark();
                p.transform.rotation=glm::normalize(glm::angleAxis(.26179939f,glm::vec3(0,1,0))*p.transform.rotation);
            } else if (k==SDLK_P && doc.item>0 && p.body<0) {
                mark();
                p.parent=p.parent<0?doc.item-1:p.parent-1;
            } else if (k==SDLK_C && p.parent<0) {
                mark();
                p.body=p.body==2?-1:p.body+1;
            } else if(k==SDLK_H) {mark();p.visible=!p.visible;}
            else if(k==SDLK_M) {mark();p.material=(p.material+1)%doc.model.materials.size();}
            else if(k==SDLK_N && doc.model.materials.size()<4096) {
                mark();
                auto copy=surface();
                copy.name+=" copy";
                p.material=unsigned(doc.model.materials.size());
                doc.model.materials.push_back(copy);
            }
        }
    }
    glm::vec2 project(glm::vec3 p) const {
        p.x-=center.x;p.z-=center.y;
        auto v=iso?glm::vec2(.7071f*(p.x-p.z),.35355f*(p.x+p.z)-.866f*p.y):glm::vec2(p.x,p.z);
        return glm::vec2((Left+Right)/2.f,365)+v*zoom;
    }
    glm::vec2 ground(glm::vec2 screen) const {
        auto v=(screen-glm::vec2((Left+Right)/2.f,365))/zoom;
        return center+(iso?glm::vec2(.7071f*v.x+1.4142f*v.y,1.4142f*v.y-.7071f*v.x):v);
    }
    glm::vec3 snap(glm::vec3 p) const {return grid?glm::round(p*4.f)*.25f:p;}
    struct Field {const char* label;float* value;float lo,hi;};
    auto fields() {
        auto& p=part();
        auto& t=p.transform;
        auto& m=surface();
        return std::array<Field,14>{{
            {"X",&t.position.x,-12,12},{"Y",&t.position.y,-3,12},{"Z",&t.position.z,-12,12},
            {"Width",&t.scale.x,.1f,9},{"Height",&t.scale.y,.1f,9},{"Depth",&t.scale.z,.1f,9},
            {"Red",&m.color.x,0,1},{"Green",&m.color.y,0,1},{"Blue",&m.color.z,0,1},
            {"Rough",&m.roughness,0,1},{"Metal",&m.metallic,0,1},{"Glow",&m.emission,0,12},
            {"Light",&p.intensity,0,40},{"Radius",&p.radius,.1f,24}
        }};
    }
    void motion(glm::vec2 at) {
        if(panning) {center=panStart; center+=dragStart-ground(at);return;}
        if(preview || doc.item<0) return;
        if(slider>=0) {
            invalidate();
            auto f=fields().at(slider);
            *f.value=std::lerp(f.lo,f.hi,std::clamp((at.x-1015.f)/115.f,0.f,1.f));
        } else if (dragging) {
            invalidate();
            auto delta=ground(at)-dragStart;
            glm::vec4 diff(delta.x,0,delta.y,0);
            if(part().parent>=0) diff=glm::inverse(matrices.at(part().parent))*diff;
            auto pos=snap(before+glm::vec3(diff));
            pos.y=before.y;
            part().transform.position=pos;
        }
    }
    static constexpr std::pair<const char*,SDL_Keycode> actions[]{
        {"+ Box",SDLK_B},{"Copy",SDLK_D},{"Delete",SDLK_DELETE},{"Undo",SDLK_Z},{"Redo",SDLK_Y},
        {"Save",SDLK_S},{"Load",SDLK_O},{"Camera",SDLK_TAB},{"Snap",SDLK_G},{"Debug",SDLK_F3},{"Play",SDLK_SPACE}};
    void press(glm::vec2 at,int button,int clicks) {
        cancel();
        if(at.y<56) {
            int n=int(at.x-Left)/87;
            if(at.x>=Left && n>=0 && n<int(std::size(actions))) key(actions[n].second);
            return;
        }
        if(at.x<Left) {
            int n=int((at.y-98)/25)+scroll;
            if(at.y>=98 && n>=0 && n<int(doc.model.parts.size())) doc.item=n;
        } else if (at.x>=Right) {
            if (!preview && doc.item>=0 && at.y>=148 && at.y<540) {
                mark();slider=int((at.y-148)/28);motion(at);
            }
        } else if(button!=SDL_BUTTON_LEFT || preview) {
            panning=true;dragStart=ground(at);panStart=center;
        } else {
            layout();
            doc.item=-1;
            auto here=ground(at);
            // Intersect the camera ray with each transformed local unit cube.
            float closest=1e6f;
            glm::vec3 dir=iso?glm::vec3(-1.22475f,-1,-1.22475f):glm::vec3(0,-1,0);
            auto origin=glm::vec3(here.x,0,here.y)-dir*1000.f;
            for(size_t i=0;i<matrices.size();++i) {
                auto inv=glm::inverse(matrices[i]);
                auto a=inv*glm::vec4(origin,1),v=inv*glm::vec4(dir,0);
                float near=0,far=closest;
                for(int axis=0;axis<3;++axis) {
                    if(std::abs(v[axis])<1e-6f) {if(std::abs(a[axis])>.5f) far=-1;continue;}
                    auto l=(-.5f-a[axis])/v[axis],h=(.5f-a[axis])/v[axis];
                    near=std::max(near,std::min(l,h));far=std::min(far,std::max(l,h));
                }
                if(near<=far){closest=near;doc.item=int(i);}
            }
            if(doc.item>=0) {
                mark();dragging=true;dragStart=here;before=part().transform.position;
            } else if(clicks>1) box(snap({here.x,.5f,here.y}));
        }
    }
    void color(uint32_t c) { SDL_SetRenderDrawColor(r,Uint8(c>>16),Uint8(c>>8),Uint8(c),255); }
    void rect(float x,float y,float w,float h,uint32_t c) {
        SDL_FRect box{x,y,w,h};color(c);SDL_RenderFillRect(r,&box);
    }
    void line(glm::vec2 a,glm::vec2 b,uint32_t c) { color(c);SDL_RenderLine(r,a.x,a.y,b.x,b.y); }
    void text(float x,float y,std::string_view s,uint32_t c=white) {
        color(c);SDL_RenderDebugText(r,x,y,std::string(s).c_str());
    }
    void draw() {
        layout();
        color(canvas);SDL_RenderClear(r);
        SDL_Rect clip{Left,56,Right-Left,642};
        SDL_SetRenderClipRect(r,&clip);
        for(int k=-40;k<=40;++k) {
            float x=std::round(center.x)+k,z=std::round(center.y)+k;
            line(project({x,0,center.y-45}),project({x,0,center.y+45}),x==0?0x3f90cf:0x20303c);
            line(project({center.x-45,0,z}),project({center.x+45,0,z}),z==0?0xcc6253:0x20303c);
        }
        faces.clear();
        for(size_t i=0;i<matrices.size();++i) {
            const auto& p=doc.model.parts[i];
            if (!p.visible && !debug) continue;
            const auto& m=doc.model.materials[p.material];
            const auto& matrix=matrices[i];
            glm::vec3 corners[8];
            for (int a=0;a<8;++a) corners[a]=matrix*glm::vec4((a&1)?.5f:-.5f,(a&2)?.5f:-.5f,(a&4)?.5f:-.5f,1);
            static constexpr int quads[][4]={{0,1,5,4},{2,6,7,3},{0,2,3,1},{4,5,7,6},{0,4,6,2},{1,3,7,5}};
            for(auto& q:quads) {
                glm::vec3 a=corners[q[0]],b=corners[q[1]],c=corners[q[2]];
                auto n=glm::normalize(glm::cross(b-a,c-a));
                const glm::vec3 view=iso?glm::vec3(1.22475f,1,1.22475f):glm::vec3(0,1,0);
                if(glm::dot(n,view)<=0) continue;
                float light=.53f+.44f*glm::dot(n,glm::vec3(.3f,.85f,-.42f))+.15f*m.metallic+.09f*(1-m.roughness);
                Face f{};
                for (size_t j=0;j<4;++j) f.v[j]=project(corners[q[j]]);
                f.depth=glm::dot((a+c)*.5f,view);
                f.rgb=glm::clamp(m.color*(light+m.emission*.3f),0.f,1.f);
                f.stroke=int(i)==doc.item?accent:debug && p.body>=0?orange:canvas;
                if (!p.visible) f.rgb*=.2f;
                faces.push_back(f);
            }
        }
        std::stable_sort(faces.begin(),faces.end(),[](auto& a,auto& b){return a.depth<b.depth;});
        for(auto& f:faces) {
            SDL_Vertex vertices[4]{};
            for(int k=0;k<4;++k) {
                vertices[k].position={f.v[k].x,f.v[k].y};
                vertices[k].color={f.rgb.x,f.rgb.y,f.rgb.z,1};
            }
            const int indices[]={0,1,2,0,2,3};
            SDL_RenderGeometry(r,nullptr,vertices,4,indices,6);
            for(int k=0;k<4;++k)line(f.v[k],f.v[(k+1)%4],f.stroke);
        }
        if(doc.item>=0) {
            const auto a=glm::vec3(matrices[doc.item][3]);
            line(project(a),project(a+glm::vec3(1,0,0)),0xff735a);
            line(project(a),project(a+glm::vec3(0,0,1)),0x54a4ff);
            if(iso) line(project(a),project(a+glm::vec3(0,1,0)),accent);
        }
        SDL_SetRenderClipRect(r,nullptr);
        rect(0,0,Width,56,panel);rect(0,56,Left,Height,panel);rect(Right,56,Width-Right,Height,panel);
        text(20,23,"bEngine  /  Scene",accent);
        for (int i=0;i<int(std::size(actions));++i) {
            auto x=Left+i*87;
            bool active=(i==7 && iso)||(i==8 && grid)||(i==9 && debug)||(i==10 && preview);
            rect(x,12,80,32,active?accent:selected);
            text(x+12,24,i==10 && preview?"Stop":actions[i].first,active?canvas:white);
        }
        text(16,72,"HIERARCHY",muted);
        scroll=std::clamp(scroll,0,std::max(0,int(doc.model.parts.size())-20));
        for(int i=scroll;i<std::min(scroll+20,int(doc.model.parts.size()));++i) {
            float y=98.f+(i-scroll)*25;
            auto& p=doc.model.parts[i];
            if(i==doc.item) rect(8,y,Left-16,23,selected);
            text(16,y+8,std::to_string(i)+(p.parent<0?"  ":"   + ")+p.name.substr(0,14),p.visible?white:muted);
        }
        text(16,618,"B  add     D  copy",muted);
        text(16,640,"S  save    O  open",muted);
        text(16,662,"Z  undo    Y  redo",muted);
        text(950,72,"INSPECTOR",muted);
        if(doc.item>=0) {
            auto& p=part();
            text(950,94,p.name.substr(0,24),accent);
            text(950,114,"Parent "+std::to_string(p.parent)+" / "+surface().name.substr(0,16));
            auto list=fields();
            for (int i=0;i<int(list.size());++i) {
                auto [label,value,lo,hi]=list[i];
                float y=158.f+i*28;
                text(950,y,label,muted);
                rect(1015,y,115,7,selected);
                rect(1015,y,115*std::clamp((*value-lo)/(hi-lo),0.f,1.f),7,i==slider?white:accent);
                text(1140,y,number(*value));
            }
            const char* names[]{"None","Fixed","Driven","Free"};
            text(950,561,std::string("C  Collider / ")+names[p.body+1],orange);
            text(950,588,"P  Parent     R  Rotate");
            text(950,613,"H  Visibility");
            text(950,638,"M  Next material");
            text(950,663,"N  Make material unique");
        }
        text(228,77,iso?"ISOMETRIC":"TOP VIEW",accent);
        text(228,99,"1 m grid   |   drag to move   |   right drag to pan   |   wheel to zoom",muted);
        if(debug) {
            rect(224,592,342,89,panel);
            text(237,605,"FRAME P95  "+number(float(profile.percentile(.95)))+" ms     "+std::to_string(matrices.size())+" nodes",accent);
            for(size_t k=0;k<std::min<size_t>(155,profile.size());++k) {
                float h=std::clamp(float(profile.latest(k).milliseconds),1.f,45.f);
                rect(548.f-2*k,666-h,1,h,h>20?orange:accent);
            }
            if(preview) text(598,660,std::to_string(preview->world->stats().bodies)+" physics bodies",orange);
        }
        rect(0,698,Width,42,selected);
        text(16,715,(preview?"PLAY   /   ":"EDIT   /   ")+pathText(path.filename())+
            (changed()?" *":"")+"     "+message);
        text(795,715,"TAB camera   SPACE play   F3 debug   G snap",accent);
    }
};
int run(int argc,char** argv) {
    bool smoke=argc>1 && std::string_view(argv[1])=="--smoke-test";
    if(!SDL_Init(SDL_INIT_VIDEO)) throw std::runtime_error(SDL_GetError());
    std::unique_ptr<SDL_Window,decltype(&SDL_DestroyWindow)> window(SDL_CreateWindow("bEngine | Scene editor",
        Width,Height,smoke?SDL_WINDOW_HIDDEN:SDL_WINDOW_RESIZABLE),SDL_DestroyWindow);
    if(!window) throw std::runtime_error(SDL_GetError());
    std::unique_ptr<SDL_Renderer,decltype(&SDL_DestroyRenderer)> renderer(SDL_CreateRenderer(window.get(),nullptr),SDL_DestroyRenderer);
    if(!renderer) throw std::runtime_error(SDL_GetError());
    auto* r=renderer.get();
    SDL_SetRenderLogicalPresentation(r,Width,Height,SDL_LOGICAL_PRESENTATION_LETTERBOX);
    auto temp=fs::temp_directory_path()/("editor-"+std::to_string(Clock::now().time_since_epoch().count())+".beprefab");
    Editor e(r,smoke?temp:fromUtf8(argc>1?argv[1]:"Scene.beprefab"));
    if(smoke) {
        e.layout();
        e.press({569,365},SDL_BUTTON_LEFT,1);e.motion({629,365});e.cancel();
        e.layout();
        if (!e.changed() || e.matrices[0][3].x!=1) throw std::runtime_error("Stale editor layout");
        if(e.part().transform.position.x!=1) throw std::runtime_error("Editor dragging");
        e.key(SDLK_B);e.key(SDLK_P);e.key(SDLK_N);
        e.press({1016,330},SDL_BUTTON_LEFT,1);e.cancel();
        if(e.surface().color.r>.02f) throw std::runtime_error("Editor slider");
        e.key(SDLK_S);e.key(SDLK_DELETE);e.key(SDLK_Z);
        if(e.changed() || e.doc.model.text()!=e.saved) throw std::runtime_error("Editor undo");
        e.key(SDLK_Y);e.key(SDLK_O);
        auto external=e.doc.model;
        external.parts.front().name="External";
        writeFileReplacing(temp,external.text());
        e.watch();
        if (e.part().name!="External") throw std::runtime_error("Editor external refresh");
        e.key(SDLK_D);
        writeFileReplacing(temp,external.text()+"\n");
        e.watch();
        bool blocked=false;
        try { e.save(); } catch (const std::runtime_error&) { blocked=true; }
        if (!blocked || e.doc.model.parts.size()!=external.parts.size()+1 ||
            readFile(temp,32u<<20)!=external.text()+"\n") throw std::runtime_error("Editor external conflict");
        e.key(SDLK_O);fs::remove(temp);
        if(e.doc.model.text()!=e.saved || e.part().body!=2) throw std::runtime_error("Editor load");
        e.key(SDLK_TAB);e.key(SDLK_SPACE);
        for (int i=0;i<60;++i) scene::simulate(e.preview->scene,*e.preview->world,1./60);
        e.draw();
        if(e.matrices[0][3].y>.7f) throw std::runtime_error("Editor simulation");
        auto* pixels=SDL_RenderReadPixels(r,nullptr);
        if(!pixels) throw std::runtime_error(SDL_GetError());
        if(argc==3 && !SDL_SaveBMP(pixels,argv[2])) throw std::runtime_error(SDL_GetError());
        SDL_DestroySurface(pixels);
        SDL_RenderPresent(r);
        e.key(SDLK_SPACE);
        e.layout();
        if(e.changed() || e.doc.model.text()!=e.saved || e.matrices[0][3].y!=e.part().transform.position.y)
            throw std::runtime_error("Editor play leaked into document");
        return 0;
    }
    auto last=Clock::now(),nextWatch=last;
    for(;;) {
        auto now=Clock::now();
        auto dt=std::chrono::duration<double>(now-last).count();last=now;
        e.profile.record({dt*1000});
        SDL_Event ev;
        while(SDL_PollEvent(&ev)) try {
            SDL_ConvertEventToRenderCoordinates(r,&ev);
            if(ev.type==SDL_EVENT_QUIT || ev.type==SDL_EVENT_WINDOW_CLOSE_REQUESTED) return 0;
            if(ev.type==SDL_EVENT_KEY_DOWN && !ev.key.repeat) e.key(ev.key.key);
            if(ev.type==SDL_EVENT_MOUSE_BUTTON_DOWN) e.press({ev.button.x,ev.button.y},ev.button.button,ev.button.clicks);
            if(ev.type==SDL_EVENT_MOUSE_BUTTON_UP) e.cancel();
            if(ev.type==SDL_EVENT_MOUSE_MOTION) e.motion({ev.motion.x,ev.motion.y});
            if(ev.type==SDL_EVENT_MOUSE_WHEEL) {
                if(ev.wheel.mouse_x<Left) e.scroll-=int(ev.wheel.y);
                else e.zoom=std::clamp(e.zoom+ev.wheel.y*6.f,16.f,196.f);
            }
        } catch(const std::exception& err){ e.message=err.what(); }
        if (now>=nextWatch) {
            nextWatch=now+std::chrono::milliseconds(500);
            try { e.watch(); } catch (const std::exception& err) { e.message=err.what(); }
        }
        if(e.preview) scene::simulate(e.preview->scene,*e.preview->world,std::min(dt,.05));
        e.draw();SDL_RenderPresent(r);SDL_Delay(12);
    }
}
}
int main(int argc,char** argv) try {
    int result=run(argc,argv);
    SDL_Quit();return result;
} catch(const std::exception& e){std::cerr<<e.what()<<'\n';SDL_Quit();return 1;}
