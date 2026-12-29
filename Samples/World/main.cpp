#include "Core/Log.hpp"
#include "../GpuBenchmark.hpp"
#include "Autoplay.hpp"
#include "GpuReplay.hpp"
#include "Interaction.hpp"
#include "Palette.hpp"
#include "Remote.hpp"
#include "Runtime/PrefabView.hpp"
#include "Platform/Paths.hpp"
#include "Renderer/Perspective.hpp"
#include "Renderer/Renderer.hpp"
#include "Runtime/WorldRenderer.hpp"
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <thread>

namespace {
using namespace be;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
constexpr uint64_t seed = 20261221;
// Over the street at the north-east end of a row of shophouses.
constexpr glm::dvec3 start{-83 * 64. + 60, 0, -21 * 64. - 61};

Mesh materials(WorldMaterials& slots) {
    auto mesh=town::palette(slots);
    // The base scene contains the reusable beacon. Only its placed copies
    // appear. Terrain and buildings arrive exclusively via WorldRenderer.
    const auto marker = town::addMaterial(mesh,{1,.42f,.05f});
    mesh.materials.back().emissive = {3,1,.1f};
    for (const int y : {-1,1}) for (const int z : {-1,1}) for (const int x : {-1,1}) {
        const glm::vec3 n{float(x),float(y),float(z)};
        mesh.vertices.push_back({n * glm::vec3(.14f,.4f,.14f), glm::normalize(n), glm::vec4(1)});
    }
    mesh.indices = {0,1,2,1,3,2, 4,6,5,5,6,7, 0,4,1,1,4,5, 2,3,6,3,7,6, 0,2,4,2,6,4, 1,5,3,3,5,7};
    mesh.parts.push_back({0, uint32_t(mesh.indices.size()), false, marker});
    mesh.parts[0].variant = 1;
    // Sky is outside all streamed geometry in the floating coordinate frame.
    const auto sky = town::addMaterial(mesh,{.52f,.71f,.95f});
    mesh.materials.back().environment = true;
    const auto corners = uint32_t(mesh.vertices.size());
    const auto first = uint32_t(mesh.indices.size());
    for (uint32_t i = 0; i < corners; ++i) {
        const auto n = mesh.vertices[i].normal;
        mesh.vertices.push_back({glm::sign(n) * 2048.f, -n, glm::vec4(1)});
    }
    for (uint32_t i = 0; i < first; ++i) mesh.indices.push_back(corners + mesh.indices[i]);
    mesh.parts.push_back({first, first, true, sky});
    mesh.parts.back().skipShadow = true;
    mesh.minimum = glm::vec3(-2048);
    mesh.maximum = glm::vec3(2048);
    mesh.nearShadowRadius = 18;
    mesh.farShadowRadius = 240;
    return mesh;
}

struct State {
    glm::dvec3 position = start;
    float yaw = -1.94f, pitch = -.13f;
    uint64_t next = 1;
    inventory::Item hand;
    std::optional<play::Agent> npc;
    play::Variables variables;
    bool initial = true;
    std::string write(const ledger::Table& table) const {
        std::ostringstream out;
        out << std::setprecision(17) << "WALK3 " << position.x << ' ' << position.y << ' ' << position.z << ' '
            << yaw << ' ' << pitch << ' ' << next << ' ' << hand.count
            << ' ' << std::quoted(npc?npc->save():"") << ' ' << variables.size();
        for(auto& [key,value]:variables) out << ' ' << key << ' ' << value;
        out << '\n' << table.text();
        return out.str();
    }
};

int run(bool smoke, const char* capture,fs::path plugin={},std::string ip={},unsigned short port=0,fs::path prefab={},bool ai=false,const bench::Options& profileOptions={}) {
    const auto started=Clock::now();
    VideoSystem video;
    const auto dir = prefPath("WorldSandbox");
    const auto head = dir / "town.sav";
    auto log = makeLogger(dir / "World.log");
    const bool online=!ip.empty();
    const bool quick = smoke && !capture && !online;
    Remote remote;
    Window window("bEngine | Streaming town", profileOptions ? profileOptions.size : ai ? (smoke ? Extent{640,480} : Extent{960,720}) :
                  quick ? Extent{640,360} : Extent{1280,720}, WindowApi::Vulkan);
    WorldOptions options;
    options.seed = seed;
    options.interactive = true;
    options.roomLighting = true;
    options.viewDistance = smoke ? 100 : 220;
    if (smoke) options.maxTiles = quick || online ? 1 : 12;
    options.simulationDistance = 96;
    options.interiorDistance = 42;
    options.uploadBytes = 4u << 20;
    options.instantiate = [](scene::Registry& scene, scene::Entity e, const WorldObject& obj) {
        if (obj.prefab != "lamp") return;
        scene.emplace<scene::Light>(e, scene::Light{{1,.45f,.12f}, 4, 8});
    };
    auto base = materials(options.materials);
    const bool trial=profileOptions.route=="knockdown", entry=profileOptions.route=="entry";
    const auto trialMaterial=trial?town::addTrialMaterials(base):0u;
    RendererOptions config;
    config.shaderDirectory = basePath() / "Shaders";
    config.atlas = basePath() / "Assets/Lighting.png";
    config.maxSamples = 1;
    config.streamedParts = 32768;
    config.streamedVertices = 262144;
    config.streamedIndices = 1048576;
    config.applicationName = "bEngine World Sandbox";
    config.validation = smoke;
    profileOptions.configure(config);
    ValidationLog validation;
    Renderer renderer(window, *log, validation, config, base);
    bench::Recorder benchmark(profileOptions,config,renderer,started,trial?"Knockdown":entry?"Entry":"Town",trial?0:seed);
    WorldRenderer display(renderer);
    if(trial||entry){
        if(trial)town::knockdown(window,renderer,profileOptions,benchmark,trialMaterial);
        else town::entry(window,renderer,display,profileOptions,benchmark,options.materials);
        if(validation.errors||validation.warnings)throw std::runtime_error("Replay validation messages");
        return 0;
    }
    if (ai) {
        int result=town::autoplay(window,renderer,display,options.materials,smoke,capture);
        if (validation.errors.load()) throw std::runtime_error("Vulkan validation error");
        return result;
    }
    if(quick) prefab=basePath()/"Assets"/"Lantern.beprefab";
    std::unique_ptr<AssetManager> library;
    AssetHandle<play::Prefab> model;
    std::unique_ptr<play::PrefabView> preview;
    std::optional<glm::dvec3> anchor;
    if(!prefab.empty()) {
        AssetOptions root;
        root.root=fs::absolute(prefab).parent_path();
        library=std::make_unique<AssetManager>(root);
        play::registerPrefabs(*library);
        model=library->loadAsync<play::Prefab>(pathText(prefab.filename()));
        library->wait();
        if(!model.ready()) throw std::runtime_error(model.error());
        preview=std::make_unique<play::PrefabView>(renderer);
    }
    double worldSeconds=0;
    std::unique_ptr<ledger::Ledger> ledger;
    std::unique_ptr<WorldRuntime> runtime;
    std::optional<uint32_t> markers;
    std::vector<glm::vec3> previousLights;
    State state;
    Interaction session;
    play::Logic logic(basePath()/"Assets"/"Town.be",std::move(plugin));
    if(!logic.poll()) throw std::runtime_error(logic.error());
    if (!smoke&&!profileOptions) session.sound=std::make_unique<audio::Output>(session.mixer);
    const auto load = [&] {
        if (ledger && ledger->saving()) ledger->finish();
        State next;
        ledger::Table table;
        table.folder = "town";
        table.origin = worldOrigin(seed);
        if (!smoke && !profileOptions && !online && fs::exists(head)) {
            const auto text = readFile(head, 64u << 20);
            const auto saved = ledger::Table::find(text);
            if (!saved || saved->origin != table.origin) throw std::runtime_error("Incompatible world save");
            std::istringstream in(text);
            std::string tag;
            auto& p = next.position;
            if (!(in >> tag >> p.x >> p.y >> p.z >> next.yaw >> next.pitch >> next.next) || (tag != "WALK1" && tag != "WALK2" && tag != "WALK3"))
                throw std::runtime_error("Invalid camera save");
            if (tag=="WALK2" || tag=="WALK3") {
                std::string guard;
                int count{};
                if (!(in>>count>>std::quoted(guard)) || count<0 || count>99) throw std::runtime_error("Invalid inventory");
                if (count) next.hand={0,count,0,{}};
                if (!guard.empty()) next.npc=play::Agent::load(guard);
            }
            if(tag=="WALK3") {
                size_t entries{};
                if(!(in>>entries) || entries>1024) throw std::runtime_error("Invalid script save");
                for(size_t i=0;i<entries;++i) {
                    std::string key;
                    double value{};
                    if(!(in>>key>>value)) throw std::runtime_error("Invalid variable");
                    next.variables[key]=value;
                }
            }
            next.initial = false;
            table = *saved;
        }
        logic.restore(next.variables);
        worldSeconds=std::clamp(logic.get("world.seconds"),0.,1e11);
        session.grip.drop();
        runtime.reset();
        ledger.reset();
        if (!smoke && !profileOptions && !online) ledger = std::make_unique<ledger::Ledger>(dir, table, std::vector{head});
        runtime = std::make_unique<WorldRuntime>(options, &display, ledger.get());
        state = next;
    };
    load();
    if(online && !remote.client.connect(ip,port)) throw std::runtime_error("Could not connect");
    window.show();
    bool walking = false;
    unsigned frames = 0;
    auto nextProgress=Clock::now();
    const auto began = Clock::now();
    auto last = began;
    auto report = began;
    std::string status;
    while (true) {
        const auto now = Clock::now();
        const double dt = profileOptions ? 1./60. : std::min(.05, std::chrono::duration<double>(now - last).count());
        last = now;
        if (smoke && now - began > std::chrono::seconds(100)) throw std::runtime_error("Town smoke test timed out");
        SDL_Event event;
        SDL_Keycode action{};
        bool jump = false, toggle = false, place = false, save = false;
        renderer.beginInput();
        while (window.pollEvent(event)) {
            if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) return 0;
            if(profileOptions)continue;
            if (event.type == SDL_EVENT_MOUSE_MOTION && (event.motion.state & SDL_BUTTON_LMASK)) {
                state.yaw += event.motion.xrel * .004f;
                state.pitch = std::clamp(state.pitch - event.motion.yrel * .004f, -1.5f, 1.5f);
            }
            if (event.type != SDL_EVENT_KEY_DOWN || event.key.repeat || smoke) continue;
            action=event.key.key;
            if(online && action!=SDLK_ESCAPE && action!=SDLK_F3 && action!=SDLK_F6) continue;
            switch (event.key.key) {
            case SDLK_ESCAPE: return 0;
            case SDLK_TAB: toggle = true; break;
            case SDLK_SPACE: jump = true; break;
            case SDLK_E: place = true; break;
            case SDLK_F3: session.debug=!session.debug; break;
            case SDLK_F6:
                writeFileReplacing(dir/"frames.csv",session.profiler.csv());
                writeFileReplacing(dir/"frames-v2.csv",session.profiler.detailedCsv());
                status="frames.csv";
                break;
            case SDLK_F5: save = true; break;
            case SDLK_F9: load(); walking = false; break;
            case SDLK_HOME: {
                state.position=start;
                state.initial=true;
                walking = false;
                break;
            }
            default: break;
            }
        }
        auto& w = *runtime;
        const bool* keys = SDL_GetKeyboardState(nullptr);
        const glm::vec2 movement{float(keys[SDL_SCANCODE_D] - keys[SDL_SCANCODE_A]),
                                 float(keys[SDL_SCANCODE_W] - keys[SDL_SCANCODE_S])};
        if(profileOptions){
            // One return trip per period (default 1,200), crossing two 64 m
            // boundaries in either direction without touching player saves.
            const auto phase=double(frames%profileOptions.period)/profileOptions.period;
            if(profileOptions.route=="stream")state.position.x=start.x+72.*(1.-std::cos(6.283185307179586*phase));
            if(profileOptions.route=="turn")state.yaw=-1.94f+float(6.283185307179586*phase);
            if(profileOptions.route=="cut")state.yaw=-1.94f+(frames/60%2?3.14f:0.f);
        }
        const float s = std::sin(state.yaw), c = std::cos(state.yaw);
        const glm::vec3 forward{s*std::cos(state.pitch), std::sin(state.pitch), -c*std::cos(state.pitch)};
        character::Drive drive{movement, state.yaw, keys[SDL_SCANCODE_LSHIFT], keys[SDL_SCANCODE_LCTRL], jump};
        if(online) {
            auto motion=glm::vec2(c,s)*movement.x+glm::vec2(s,-c)*movement.y;
            if(!remote.update(w,dt,motion,state.position,forward,action,state.hand,session.prompt)) {
                SDL_Delay(2);
                continue;
            }
            state.initial=false;
        } else if (!walking && !smoke && !profileOptions && !state.initial) {
            const glm::dvec3 move = glm::vec3(c,0,s)*movement.x + forward*movement.y +
                glm::vec3(0, float(keys[SDL_SCANCODE_SPACE] - keys[SDL_SCANCODE_LCTRL]), 0);
            state.position += move * dt * (drive.sprint ? 40. : 9.);
        }
        const auto focus = worldChunk(state.position);
        const auto previous = w.origin();
        // The number of polls while the initial tiles stream in depends
        // on the worker. Do not advance simulation time on those polls.
        w.update(state.position, profileOptions&&!frames?0.:dt, walking ? &drive : nullptr);
        if (w.settled() && w.stats().rejected && !w.ready(focus)) throw std::runtime_error(w.stats().lastError);
        if (state.initial && w.ready(focus)) {
            const auto p = w.local(state.position);
            const auto hit = w.physics()->cast(p + glm::vec3(0,1800,0), p - glm::vec3(0,1800,0), 0, physics::SeeLevel);
            if (!hit) throw std::runtime_error("Missing town surface");
            state.position.y = hit.point.y + 7.5;
            state.initial = false;
        }
        if(profileOptions&&w.stats().rejected)throw std::runtime_error("Benchmark tile rejected: "+w.stats().lastError);
        if (state.initial || ((smoke||(profileOptions&&!frames)) && !w.settled())) {
            if(profileOptions&&now>=nextProgress){
                const auto& s=w.stats();
                log->info("Initial town | {} of {} tiles | {} pending | {} world bytes",s.tiles,s.desired,s.queued,s.gpuBytes);
                nextProgress=now+std::chrono::seconds(5);
            }
            SDL_Delay(2);
            continue;
        }
        if(profileOptions&&!frames)
            log->info("Town ready | {} tiles | {} buildings | {} interiors | {} ms",
                      w.stats().tiles,w.stats().buildings,w.stats().interiors,
                      std::chrono::duration_cast<std::chrono::milliseconds>(now-started).count());
        if (smoke && (w.stats().rejected || !w.stats().interiors || !renderer.streamedParts()))
            throw std::runtime_error("Incomplete streamed scene: " + w.stats().lastError);
        if (toggle && w.ready(focus)) {
            if (!walking) {
                const auto p = w.local(state.position);
                const auto hit = w.physics()->cast(p, p - glm::vec3(0,1000,0), 0, physics::SeeLevel);
                if (hit) { w.motor().reset(hit.point + glm::vec3(0,.04f,0), state.yaw); walking = true; }
            } else walking = false;
        }
        if (walking) state.position = w.absolute(w.motor().state().feet + glm::vec3(0,1.55f,0));
        const auto eye = w.local(state.position);
        if (place || (quick && frames == 1 && state.next == 1)) {
            const auto hit = w.physics()->cast(eye, eye + forward * 100.f, 0, physics::SeeLevel);
            if (hit) {
                const auto pt = w.absolute(hit.point + glm::vec3(0,.41f,0));
                if (w.ready(worldChunk(pt))) w.spawn(state.next++, pt, {"lamp", {}, {.14f,.4f,.14f}, physics::Motion::Fixed});
            }
        }
        if (!online && action==SDLK_G) {
            auto at=state.position+glm::dvec3(forward)*1.8;
            if(w.ready(worldChunk(at))) w.spawn(state.next++,at,{"crate",{},{.14f,.4f,.14f},physics::Motion::Free,3});
        }
        try {
            if(!online) session.update(w,state.position,forward,dt,action,state.hand,state.npc,logic);
        } catch (const std::runtime_error& e) {
            if(smoke) throw;
            status=e.what();
        }
        if (save && ledger) {
            state.variables=logic.variables();
            state.variables["world.seconds"]=worldSeconds;
            w.save(head, [&](const auto& table) { return state.write(table); });
            status = "Saving";
        }
        if (ledger) for (const auto& n : ledger->notices()) {
            status = n.kind == ledger::Notice::Kind::Saved ? "Saved" : n.reason;
            log->info("{}", status);
        }
        scene::DrawList draws;
        w.scene().gather(draws);
        std::vector<glm::vec3> lights;
        for (const auto& light : draws.lights) lights.emplace_back(light.positionRadius);
        w.scene().each<WorldObject>([&](scene::Entity e,const WorldObject& o) {
            if (o.prefab=="crate") lights.push_back(w.scene().local(e).position);
        });
        if (state.npc && w.ready(worldChunk(state.npc->feet))) {
            auto p=w.local(state.npc->feet);
            lights.push_back(p+glm::vec3(0,.4f,0));
            lights.push_back(p+glm::vec3(0,1.2f,0));
        }
        if(online) remote.markers(w,lights);
        if (lights != previousLights) {
            if (markers) renderer.removeChunk(*markers);
            markers.reset();
            std::vector<DrawRange> parts;
            for (auto p : lights) {
                auto d = base.parts.front();
                d.variant = 0;
                d.originHeight = {p, -1};
                d.center = p;
                d.radius = .5f;
                d.drawDistance = 120;
                d.placement = {1,0};
                parts.push_back(d);
            }
            if (!parts.empty()) markers = renderer.addChunk(parts);
            previousLights = std::move(lights);
        }
        if(preview) {
            if(!anchor) anchor=state.position+glm::dvec3(forward)*4.-glm::dvec3(0,.9,0);
            if(now-report>std::chrono::milliseconds(250)) library->poll();
            if(preview->refresh(model,w.local(*anchor))) status="Prefab "+std::to_string(model.version());
            if(!model.error().empty()) status=model.error();
            preview->lights(draws.lights);
        }
        if (now - report > std::chrono::milliseconds(250)) {
            report = now;
            if(!smoke && !profileOptions && logic.poll()) status="Logic "+std::to_string(logic.revision());
            if(!logic.error().empty()) status=logic.error();
            window.setTitle(std::string("bEngine | ") + (online?"Online":walking ? "Walk" : "Fly") + (online?" | F L R T | ":" | Tab  F  E  F5  F9 | ") +
                std::to_string(w.stats().tiles) + "/" + std::to_string(w.stats().desired) + " tiles | " +
                std::to_string(w.stats().interiors) + " interiors | score "+std::to_string(int(std::clamp(logic.get("score"),-1e9,1e9)))+" | bag " + std::to_string(state.hand.count) +
                " | "+session.prompt+" "+status+(session.debug?" | p95 "+std::to_string(int(session.profiler.percentile(.95)))+
                "ms | "+std::to_string(w.stats().gpuBytes>>20)+" MiB | "+std::to_string(w.physics()->stats().bodies)+" bodies":""));
        }
        const auto size = window.pixelSize();
        if (window.isMinimized() || size.width <= 0 || size.height <= 0) { SDL_Delay(16); continue; }
        auto view = perspectiveView(size, eye, eye + forward, 1.f, .05f, 8000.f, std::chrono::duration<float>(now - began).count());
        if(profileOptions){
            if(size!=profileOptions.size)throw std::runtime_error("Benchmark output size changed");
            view.seconds=float(frames)/60.f;
        }
        view.cameraCut = !frames || previous != w.origin() || (profileOptions.route=="cut"&&frames%60==0);
        worldSeconds+=dt;
        play::Clock calendar{online?remote.client.state().tick:uint64_t(worldSeconds*play::Clock::Hz)};
        auto sky=calendar.sample();
        view.solarHour=sky.hour;
        view.exposureEV=float(std::clamp(logic.get("exposure"),-5.,5.));
        view.environment.enabled = true;
        view.environment.clouds = !smoke;
        view.environment.weather=sky.weather;
        if(profileOptions.route=="weather")bench::weather(view,frames);
        view.lights = std::span(draws.lights).first(std::min<size_t>(8, draws.lights.size()));
        std::vector<Sprite> hud;
        auto rect=[&](float x,float y,float width,float height,glm::vec4 color) {
            Sprite item;
            item.rect={x/size.width,y/size.height,width/size.width,height/size.height};
            item.tint=color;
            item.effect.w=-1;
            hud.push_back(item);
        };
        if(!smoke || quick) town::crosshair(size,!session.prompt.empty(),rect);
        if(session.debug) {
            rect(15,15,250,86,{0,.02f,.04f,.76f});
            auto& profile=session.profiler;
            for(size_t k=0;k<profile.size();++k) {
                const auto& f=profile.latest(k);
                auto h=float(std::clamp(f.milliseconds*2,1.,76.));
                rect(259.f-float(k),96-h,1,h,h<34?glm::vec4(.13f,.88f,.7f,1):glm::vec4(1,.51f,.14f,1));
            }
            rect(20,63,240,1,{1,1,1,.5f});
        }
        view.overlay=hud;
        profileOptions.configure(view);
        const auto rendered=Clock::now();
        const bool shown=renderer.draw(view,profileOptions?profileOptions.shot(frames):smoke && frames == 2 ? capture : nullptr);
        const auto finished=Clock::now();
        const auto ms=[](auto duration){return std::chrono::duration<double,std::milli>(duration).count();};
        if(profileOptions){
            if(!shown)throw std::runtime_error("Benchmark presentation changed");
            const auto& s=w.stats();
            if(benchmark.submitted(renderer,now,view,{s.tiles,s.queued,s.gpuBytes,s.rejected,
                    w.physics()->stats().milliseconds,s.commitMilliseconds,s.readyMilliseconds,
                    s.desired,s.uploadedBytes,s.commits,s.cancelled,w.ready(focus)})){
                if(validation.errors||validation.warnings)throw std::runtime_error("Benchmark validation messages");
                break;
            }
        }
        const auto gpu=renderer.timings();
        play::FrameSample result{};
        result.submission=gpu.key.submission;
        result.generation=gpu.key.generation;
        result.timed=gpu.timed;
        result.counted=gpu.countsValid;
        result.presented=gpu.presented;
        result.gpu=gpu.gpuTotal;
        result.draws=gpu.draws;
        result.triangles=gpu.passTriangles[FrameTimings::Scene];
        result.wait=gpu.wait;
        result.acquire=gpu.acquire;
        result.record=gpu.record;
        result.submit=gpu.submit;
        result.present=gpu.present;
        result.external=gpu.external;
        session.profiler.complete(result);
        if(const auto id=renderer.lastSubmission();id.submission)
            session.profiler.record({ms(finished-now),ms(rendered-now),ms(finished-rendered),
                w.stats().commitMilliseconds,w.stats().tiles,w.stats().queued,w.stats().gpuBytes,w.physics()->stats().bodies,
                w.physics()->stats().milliseconds,0,0,0,id.submission,id.generation});
        if(!shown)continue;
        ++frames;
        // Exercise changes while previous draws are in flight. The quick
        // test adds a lamp, then reloads the starting tile without a save.
        if (quick && frames == 2) {
            if (previousLights.size() != 1) throw std::runtime_error("Could not place the test lamp");
            load();
            continue;
        }
        if (smoke && frames == 3) {
            if (quick && !previousLights.empty()) throw std::runtime_error("Stale lamp after reload");
            if (validation.errors.load()) throw std::runtime_error("Vulkan validation error");
            std::cout << w.stats().tiles << " tiles, " << w.stats().buildings << " buildings, " << w.stats().interiors << " interiors, "
                      << renderer.streamedParts() << " parts\n";
            break;
        }
    }
    return 0;
}
} // namespace

int main(int argc, char** argv) try {
    if (argc == 1) return run(false, nullptr);
    if(std::string_view(argv[1])=="--gpu-benchmark"){
        bench::Options options;
        for(int i=1;i<argc;++i)if(!options.parse(i,argc,argv))
            throw std::invalid_argument("Invalid town benchmark option");
        if(options.bounds)throw std::invalid_argument("Town geometry already has bounds");
        if(options.period!=1200&&options.route!="stream")throw std::invalid_argument("Use --gpu-period with stream");
        return run(false,nullptr,{},{},0,{},false,options);
    }
    if (argc==2 && std::string_view(argv[1])=="--ai-playtest") return run(false,nullptr,{},{},0,{},true);
    if (argc<=3 && std::string_view(argv[1])=="--ai-smoke-test")
        return run(true,argc==3?argv[2]:nullptr,{},{},0,{},true);
    if (argc==4 && (std::string_view(argv[1])=="--connect" || std::string_view(argv[1])=="--connect-test")) {
        auto port=std::stoi(argv[3]);
        if(port<1 || port>65535) throw std::invalid_argument("Invalid port");
        return run(std::string_view(argv[1])=="--connect-test",nullptr,{},argv[2],static_cast<unsigned short>(port));
    }
    if (argc==3 && std::string_view(argv[1])=="--prefab") return run(false,nullptr,{},{},0,fromUtf8(argv[2]));
    if (argc==3 && std::string_view(argv[1])=="--plugin") return run(false,nullptr,fromUtf8(argv[2]));
    if (std::string_view(argv[1]) == "--smoke-test" && argc <= 3) return run(true, argc == 3 ? argv[2] : nullptr);
    throw std::invalid_argument("Usage: bEngineWorldSandbox [--smoke-test [file.png] | --ai-playtest | --ai-smoke-test [file.png] | --plugin path | --prefab file | --connect IPv4 port]");
} catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
