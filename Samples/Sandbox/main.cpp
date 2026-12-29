#include "Core/Log.hpp"
#include "Platform/Window.hpp"
#include "Gyroscope.hpp"
#include "Controls.hpp"
#include "Platform/Paths.hpp"
#include "Assets/Gltf.hpp"
#include "Renderer/Renderer.hpp"
#include "Renderer/Daylight.hpp"
#include "Hud.hpp"
#include "LaunchScreen.hpp"
#include "../GpuBenchmark.hpp"
#include "WaterFixture.hpp"

#include <SDL3/SDL_main.h>
#include <algorithm>
#include <chrono>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <stdexcept>
#include <string_view>

namespace {

std::filesystem::path logPath() {
    try { return be::prefPath("Sandbox") / "Logs" / "bEngine.log"; }
    catch (const std::exception&) { return {}; }
}

be::Extent startupSize() {
    const auto display = SDL_GetPrimaryDisplay();
    double scale = SDL_GetDisplayContentScale(display);
    if (scale <= 0) {
        scale = 1.0;
    }
    SDL_Rect bounds{};
    if (SDL_GetDisplayUsableBounds(display, &bounds)) {
        // Leave space for the frame and title bar on smaller displays.
        scale = std::min({scale, (bounds.w - 32) / 1280.0, (bounds.h - 72) / 720.0});
    }
    const int units = std::max(40, static_cast<int>(std::floor(80 * scale)));
    return {16 * units, 9 * units};
}

void runSoftware(spdlog::logger& log, bool smokeTest, const char* capture) {
    SDL_SetHint(SDL_HINT_FRAMEBUFFER_ACCELERATION, "0");
    be::VideoSystem video;
    log.info("SDL {}.{}.{} / {} / {}", SDL_MAJOR_VERSION, SDL_MINOR_VERSION,
             SDL_MICRO_VERSION, SDL_GetPlatform(), SDL_GetCurrentVideoDriver());

    be::Window window("bEngine Sandbox", smokeTest ? be::Extent{1280, 720} : startupSize());
    LaunchScreen launch;
    be::Extent lastSize{};
    bool lastFullscreen = false;
    const auto present = [&] {
        const auto size = window.pixelSize();
        if (window.isMinimized() || size.width <= 0 || size.height <= 0) {
            return;
        }
        const bool fullscreen = window.isFullscreen();
        if (lastSize != size || lastFullscreen != fullscreen) {
            const std::string resolution = std::to_string(size.width) + " x " + std::to_string(size.height);
            window.setTitle("bEngine Sandbox  |  P0  |  " BENGINE_CONFIG "  |  " + resolution);
            log.info("Window {} ({})", resolution, fullscreen ? "fullscreen" : "windowed");
            lastSize = size;
            lastFullscreen = fullscreen;
        }
        launch.draw(window.handle());
    };

    window.show();
    present();
    if (smokeTest) {
        if (capture && !SDL_SavePNG(SDL_GetWindowSurface(window.handle()), capture)) {
            throw std::runtime_error(std::string("Save frame: ") + SDL_GetError());
        }
        return;
    }
    for (;;) {
        const auto events = sandbox::pollControls(window, true);
        if (events.closeRequested) {
            break;
        }
        if (events.toggleFullscreen) {
            window.toggleFullscreen();
        }
        if (events.redraw || events.toggleFullscreen) {
            present();
        }
    }
}

struct Options {
    be::bench::Options bench;
    bool water{};
    bool gyro{};
    std::filesystem::path scene;
    bool software{};
    bool smoke{};
    bool stress{};
    bool wireframe{};
    bool hud = true;
    bool rays{}, probe{}, motion{}, animate{};
    float hour = 15.0f, exposure = 0.0f;
    be::DlssMode upscaling = be::DlssMode::Native;
    uint32_t multiplier = 1;
#ifdef NDEBUG
    bool validation = false;
#else
    bool validation = true;
#endif
    std::string gpu;
    const char* capture{};
};

void parse(Options& opt, int argc, char** argv) {
    const auto number = [](std::string_view text,float low,float high) {
        float value{};
        const auto last = text.data()+text.size();
        const auto [end,error] = std::from_chars(text.data(),last,value);
        if (error!=std::errc{} || end!=last || !std::isfinite(value) || value<low || value>high)
            throw std::invalid_argument("Invalid hour or exposure");
        return value;
    };
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (opt.bench.parse(i,argc,argv))continue;
        if (arg=="--water-fixture")opt.water=true;
        else if (arg == "--p0") opt.software = true;
        else if (arg == "--p1") opt.gyro = true;
        else if (arg == "--rt") opt.rays = true;
        else if (arg == "--rtx-info") opt.probe = opt.smoke = true;
        else if (arg == "--fg" && i+1 < argc) {
            const auto scale = number(argv[++i],2,6);
            if (std::floor(scale)!=scale) throw std::invalid_argument("Expected an integer FG multiplier");
            opt.multiplier = uint32_t(scale);
        }
        else if (arg == "--motion") opt.motion = true;
        else if (arg == "--cycle") opt.animate = true;
        else if (arg == "--hour" && i+1<argc) opt.hour = number(argv[++i],0,24);
        else if (arg == "--ev" && i+1<argc) opt.exposure = number(argv[++i],-4,4);
        else if (arg == "--dlss" && i+1<argc) {
            const std::string_view mode(argv[++i]);
            if (mode=="quality") opt.upscaling = be::DlssMode::Quality;
            else if (mode=="balanced") opt.upscaling = be::DlssMode::Balanced;
            else if (mode=="performance") opt.upscaling = be::DlssMode::Performance;
            else if (mode=="dlaa") opt.upscaling = be::DlssMode::DLAA;
            else throw std::invalid_argument("DLSS modes: quality, balanced, performance, dlaa");
        }
        else if (arg == "--scene" || !arg.starts_with("--")) {
            if (arg == "--scene" && i+1 == argc) throw std::invalid_argument("--scene expects a local model");
            const std::string_view file = arg == "--scene" ? std::string_view(argv[++i]) : arg;
            opt.scene = be::fromUtf8(file);
        }
        else if (arg == "--wireframe") opt.wireframe = true;
        else if (arg == "--no-hud") opt.hud = false;
        else if (arg == "--validate") opt.validation = true;
        else if (arg == "--gpu" && i+1 < argc) opt.gpu = argv[++i];
        else if (arg == "--gpu-test") opt.stress = opt.smoke = opt.validation = true;
        else if (arg == "--smoke-test") {
            opt.smoke = true;
            if (i+1 < argc && !std::string_view(argv[i+1]).starts_with("--")) opt.capture = argv[++i];
        } else {
            throw std::invalid_argument(std::string("Invalid argument: ") + argv[i]);
        }
    }
    if(opt.bench.configured&&!opt.bench)throw std::invalid_argument("GPU options require --gpu-benchmark");
    if(opt.bench){
        if(opt.bench.period!=1200)throw std::invalid_argument("Use --gpu-period in a town stream benchmark");
        if(opt.smoke||opt.software||opt.gyro||opt.animate||opt.bench.route=="stream"||
           opt.bench.route=="entry"||opt.bench.route=="knockdown")
            throw std::invalid_argument("Use a fixed Vulkan scene for the GPU benchmark");
        opt.validation|=opt.bench.validate;
    }
    if(opt.water&&(!opt.bench||!opt.scene.empty()))throw std::invalid_argument("Water fixture requires an isolated benchmark");
    if (opt.stress && opt.software) throw std::invalid_argument("--gpu-test requires Vulkan");
    if ((opt.software || opt.gyro) && (opt.rays || opt.probe || opt.multiplier>1 || opt.upscaling != be::DlssMode::Native))
        throw std::invalid_argument("RTX features require a P3 scene");
    if ((opt.software || opt.gyro) && !opt.scene.empty()) throw std::invalid_argument("Choose a single scene");
}

void runVulkan(spdlog::logger& log, const Options& opt, be::ValidationLog& stats) {
    using Clock = std::chrono::steady_clock;
    be::VideoSystem video;
    const auto root = be::basePath();
    const auto started=Clock::now();
    const auto initial = opt.bench ? opt.bench.size : opt.smoke ? be::Extent{1280,720} : startupSize();
    const std::string title = opt.gyro ? "bEngine Sandbox  |  P1" : "bEngine Sandbox  |  P3";
    be::Window window(title.c_str(),initial,be::WindowApi::Vulkan);
    Gyroscope scene;
    std::optional<be::FreeCamera> camera;
    be::StaticScene asset;
    if (opt.gyro) {
        asset.mesh = scene.buildMesh();
    } else if(opt.water){
        asset=sandbox::waterFixture();
        camera.emplace(asset,initial);
    } else {
        const auto path = opt.scene.empty() ? root / "Assets" / "Cloister.glb" : opt.scene;
        log.info("Loading {}", be::pathText(path.filename()));
        asset = be::loadGltf(path);
        if (opt.scene.empty()) {
            for (auto& m : asset.mesh.materials) m.environment = m.unlit && m.textures[0]>=0;
        }
        camera.emplace(asset,initial);
        log.info("glTF: {} draws | {} materials | {} images | {} camera", asset.mesh.parts.size(),
                 asset.mesh.materials.size(),asset.mesh.textures.size(),asset.camera ? "authored" : "automatic");
    }
    if(opt.bench&&opt.bench.bounds){
        for(auto& part:asset.mesh.parts)
            if(part.radius>0&&!asset.mesh.materials.at(part.material).animatedCaster)part.drawDistance=100000.f;
    }
    const auto loaded=Clock::now();
    be::RendererOptions options{root / "Shaders", root / "Assets" /
                          (opt.gyro ? "Hud.png" : "Lighting.png"), opt.gpu, opt.validation,
                          opt.rays,opt.probe,opt.upscaling,opt.multiplier};
    options.applicationName = "bEngine Sandbox";
    opt.bench.configure(options);
    be::Renderer renderer(window, log, stats, options, asset.mesh);
    be::bench::Recorder benchmark(opt.bench,options,renderer,started,
        opt.water?"water":opt.scene.empty()?"Cloister":be::pathText(opt.scene));
    if(opt.smoke||opt.bench)
        log.info("Startup | asset {:.2f} ms | renderer {:.2f} ms",
                 std::chrono::duration<double,std::milli>(loaded-started).count(),
                 std::chrono::duration<double,std::milli>(Clock::now()-loaded).count());
    asset = {};
    if (opt.probe) return;
    if (opt.wireframe && !renderer.supportsWireframe()) {
        throw std::runtime_error("Wireframe unsupported on the selected GPU");
    }
    window.show();
    const auto start = Clock::now();
    auto previous = start;
    auto sampleStart = start;
    float seconds = 0;
    uint32_t frames = 0, sampleFrames = 0;
    bool paused = false, wire = opt.wireframe, retry = false, suspended = false;
    bool hud = opt.hud;
    bool cycle = opt.animate, motion = opt.motion;
    float hour = opt.hour, ev = opt.exposure;
    int preset = 0;
    constexpr std::array<float,4> hours{15.f,17.75f,22.f,9.5f};
    std::array<be::PointLight,8> lanterns{};
    const std::array<glm::vec4,8> fixtures{{
        {-1.85f,0.6f,9.65f,3.f}, {1.85f,0.6f,9.65f,3.f},
        {-3.75f,0.8f,4.65f,4.8f}, {3.75f,0.8f,4.65f,4.8f},
        {-1.12f,1.6f,0.87f,4.2f}, {1.12f,1.6f,0.87f,4.2f},
        {-6.03f,1.4f,-4.4f,4.7f}, {6.03f,1.4f,-4.4f,4.7f}
    }};
    std::vector<be::Sprite> sprites;
    be::Extent lastSize{};
    int fps = 0;
    const uint32_t testFrames = opt.stress ? 48 : (opt.multiplier>1 ? 240 : 5);
    while (true) {
        if (opt.smoke && Clock::now() - start > std::chrono::seconds(20)) {
            throw std::runtime_error("Timed out waiting for Vulkan presentation");
        }
        const auto iteration=Clock::now();
        const bool idle = paused || window.isMinimized();
        if (!idle) renderer.beginInput();
        auto input = sandbox::pollControls(window, idle && !opt.smoke && !retry);
        if(opt.bench&&!input.closeRequested)input={};
        if (input.closeRequested) {
            if (opt.smoke||opt.bench) throw std::runtime_error("Window closed during GPU test");
            break;
        }
        if (input.toggleFullscreen) window.toggleFullscreen();
        if (opt.gyro && input.togglePause) paused = !paused;
        if (input.toggleOverlay) hud = !hud;
        if (input.toggleMotion) motion = !motion;
        if (input.animateSun) cycle = !cycle;
        if (input.cycleTime) {
            preset = (preset+1)%int(hours.size());
            hour = hours[preset];
            cycle = false;
        }
        ev = std::clamp(ev + 0.25f*float(input.exposureSteps),-4.f,4.f);
        const bool changeWire = input.toggleWireframe || (opt.gyro && input.pressedW);
        if (changeWire && renderer.supportsWireframe()) wire = !wire;
        if (input.resetView) seconds = 0;
        if (opt.gyro) scene.input(input);
        const auto now = Clock::now();
        const float delta = std::chrono::duration<float>(now - previous).count();
        previous = now;
        const auto size = window.pixelSize();
        if (window.isMinimized() || size.width <= 0 || size.height <= 0) {
            suspended = true;
            retry = false;
            if (opt.smoke) SDL_Delay(10);
            continue;
        }
        const bool resetTiming = suspended || input.togglePause || size != lastSize;
        if(opt.bench&&size!=opt.bench.size)throw std::runtime_error("Benchmark output size changed");
        if (cycle && !resetTiming) hour = std::fmod(hour+std::min(delta,0.05f)*0.6f,24.f);
        suspended = false;
        if (paused && !opt.smoke && !retry && !resetTiming && !input.redraw && !input.toggleFullscreen &&
            !input.toggleOverlay && !changeWire && !input.resetView &&
            input.dragX == 0 && input.dragY == 0 && input.wheel == 0) {
            continue;
        }
        if (!resetTiming && !idle && !paused && !input.resetView) {
            seconds += opt.smoke ? 0.0f : std::min(delta, 0.05f);
        }
        if (opt.stress) {
            seconds = float(frames) * 0.12f;
            wire = frames >= 12 && frames < 24 && renderer.supportsWireframe();
        }
        const double elapsed = std::chrono::duration<double>(now - sampleStart).count();
        const bool updateFps = elapsed >= 0.5 && !paused && !opt.smoke && !opt.bench;
        if (updateFps || resetTiming) {
            // Minimized, paused and resized windows start a fresh measurement.
            fps = resetTiming ? 0 : int(std::round(sampleFrames/elapsed));
            sampleStart = now;
            sampleFrames = 0;
        }
        if (resetTiming || updateFps || changeWire || input.toggleOverlay || input.cycleTime ||
            input.toggleMotion || input.exposureSteps ||
            (opt.stress && (frames == 12 || frames == 24))) {
            layoutHud(sprites,size,fps,paused,wire,!opt.gyro,
                      {renderer.rayShadows(),opt.multiplier>1,motion,opt.upscaling,hour});
            const auto internal = renderer.renderSize();
            const auto mode = renderer.usingDlss() ?
                "  |  DLSS " + std::to_string(internal.width) + "x" + std::to_string(internal.height) : "";
            window.setTitle(title + "  |  Vulkan 1.3  |  " + renderer.gpuName() +
                            "  |  " + std::to_string(size.width) + " x " + std::to_string(size.height) +
                            (renderer.rayShadows() ? "  |  RT" : "") + (internal.width>0 ? mode : "") +
                            (opt.multiplier>1 ? "  |  FG " + std::to_string(opt.multiplier) + "x (base FPS)" : "") +
                            (wire ? "  |  Wireframe" : "") + (motion ? "  |  Motion" : "") +
                            (camera ? "  |  EV " + std::to_string(ev).substr(0,ev<0?5:4) : "") +
                            (paused ? "  |  Paused" : (fps ? "  |  " + std::to_string(fps) + " FPS" : "")));
            if (size != lastSize) log.info("Window {}x{} ({})",size.width,size.height,
                                          window.isFullscreen() ? "fullscreen" : "windowed");
            lastSize = size;
        }
        const auto capture = opt.bench ? opt.bench.shot(frames) :
            opt.smoke && frames + 1 == testFrames ? opt.capture : nullptr;
        if (opt.bench){
            seconds=opt.bench.route=="static"?0.f:float(frames)/60.f;
            if(camera&&(opt.bench.route=="turn"||opt.bench.route=="cut")){
                be::CameraInput pan{};
                pan.dragX=std::cos(float(frames)*.025f)*3.f;
                pan.resetView=opt.bench.route=="cut"&&frames%60==0;
                camera->update(pan,{},1.f/60.f);
            }
        }
        if (camera && !opt.smoke&&!opt.bench) camera->update(input,input.movement,resetTiming?0.0f:std::min(delta,0.05f));
        if (camera && opt.stress) {
            be::CameraInput look{};
            look.dragX = 3.0f;
            look.resetView = frames >= 36;
            camera->update(look,{0,0,1,false},0.05f);
        } else if (camera && opt.smoke && (opt.multiplier>1 || opt.motion)) {
            be::CameraInput pan{};
            pan.dragX = std::cos(float(frames)*0.025f)*(opt.motion ? 3.0f : 1.7f);
            camera->update(pan,opt.motion ? be::Movement{0,0,1,true} : be::Movement{},1.f/60.f);
        }
        auto view = camera ? camera->view(size,seconds,wire) : scene.view(size,seconds,wire);
        view.cameraCut = resetTiming || input.resetView || input.cycleTime || (opt.stress && frames==36);
        view.solarHour = opt.stress && frames<36 ? 9.f + float(frames)*0.24f : hour;
        view.exposureEV = ev;
        view.showMotion = motion;
        if(opt.bench&&opt.bench.route=="cut"&&frames%60==0)view.cameraCut=true;
        if(opt.bench&&opt.bench.route=="weather"){
            be::bench::weather(view,frames);
            view.reflectionPlanes={0,-2};
        }
        if (camera && opt.scene.empty()) {
            const auto sun = be::daylight(view.solarHour);
            const float power = (1-sun.day)*1.72f + 0.36f*sun.sunset;
            if (power>0.005f) {
                for (size_t j=0;j<lanterns.size();++j) {
                    const float flicker = 1+0.047f*std::sin(seconds*2.9f+float(j)*1.37f);
                    lanterns[j] = {fixtures[j],{1,0.368f,0.099f,power*flicker}};
                }
                view.lights = lanterns;
            }
        }
        if (hud) view.overlay = sprites;
        opt.bench.configure(view);
        retry = !renderer.draw(view,capture);
        if(opt.smoke)log.info("Smoke frame {} | {:.2f} ms since loop start | submission {} | retry {}",
            frames+1,std::chrono::duration<double,std::milli>(Clock::now()-start).count(),
            renderer.lastSubmission().submission,retry);
        if(opt.bench){
            if(retry)throw std::runtime_error("Benchmark presentation changed");
            if(benchmark.submitted(renderer,iteration,view)){++frames;break;}
        }
        if (retry) {
            SDL_Delay(8);
            continue;
        }
        ++frames;
        ++sampleFrames;
        if (opt.smoke && frames == testFrames) break;
        if (opt.stress && (frames == 8 || frames == 24 || frames == 36)) {
            const be::Extent next = frames == 8 ? be::Extent{960,640} :
                                    frames == 24 ? be::Extent{800,720} : be::Extent{1280,720};
            if (!SDL_SetWindowSize(window.handle(),next.width,next.height) || !SDL_SyncWindow(window.handle())) {
                throw std::runtime_error(SDL_GetError());
            }
        }
    }
    log.info("Presented {} Vulkan frames", frames);
}

} // namespace

int main(int argc, char** argv) {
    Options opt;
    std::shared_ptr<spdlog::logger> log;
    try {
        parse(opt, argc, argv);
        const auto file = opt.smoke && !opt.probe ? std::filesystem::path{} : logPath();
        log = be::makeLogger(file);
        if (file.empty() && !opt.smoke) {
            log->warn("No writable preferences directory: {}", SDL_GetError());
        }
        log->info("Starting bEngine Sandbox {} ({})", opt.software ? "P0" : (opt.gyro ? "P1" : "P3"), BENGINE_CONFIG);
        if (opt.software) {
            runSoftware(*log,opt.smoke,opt.capture);
        } else {
            be::ValidationLog stats;
            runVulkan(*log,opt,stats);
            if (opt.validation) {
                log->info("Vulkan validation: {} errors, {} warnings",stats.errors.load(),stats.warnings.load());
                if (stats.errors || ((opt.smoke||opt.bench) && stats.warnings)) return EXIT_FAILURE;
            }
        }
        log->info("Shutdown complete");
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        if (log) {
            log->critical("Startup or runtime failure: {}", error.what());
        }
        if (!opt.smoke&&!opt.bench) {
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "bEngine Sandbox", error.what(), nullptr);
        }
        return EXIT_FAILURE;
    }
}
