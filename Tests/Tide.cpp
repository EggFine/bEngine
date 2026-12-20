#include "Game.hpp"
#include "Core/Utf8.hpp"

#include <SDL3/SDL_main.h>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <stdexcept>

namespace {
using namespace tide;

fs::path utf8(std::string_view bytes) { return std::u8string(bytes.begin(), bytes.end()); }

void check(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
}

struct Scratch {
    fs::path root;
    Scratch() {
        const auto suffix = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
        root = fs::temp_directory_path() / utf8("bEngine-潮汐-" + suffix);
        check(fs::create_directory(root), "Cannot create isolated test profile");
    }
    ~Scratch() {
        std::error_code ec;
        for (auto file : {"slot1.sav", "slot2.sav", "slot3.sav", "Tide.vn", "pixel.png"})
            fs::remove(root / file, ec);
        fs::remove(root, ec);
    }
};

void testRenderer(be::Renderer2D& r, const fs::path& assets, const fs::path& temp) {
    r.setFont(assets / "Tide.ttf");
    check(r.hasGlyph(U'夏'), "Missing Chinese glyph");
    const be::TextStyle style{32, {}, 0, 40};
    check(r.measure("一二，三", style, 65).y == 120, "Punctuation wrapped onto a new line");
    check(r.measure("海\n风", style).y == 80, "Explicit line break");
    check(r.measure("", style).x == 0, "Empty string");
    r.loadImage("portrait", assets / "xia.png");
    const auto size = r.imageSize("portrait");
    check(size.width > 0 && size.height > 0, "Portrait dimensions");
    r.begin({12, 34, 56});
    r.fill({100, 100, 100, 100}, {255, 0, 0});
    r.fill({100, 100, 100, 100}, {0, 0, 255, 128});
    r.image("portrait", {300, 100, 150, 200}, {}, 15, true, Rect2D{0, 0, 100, 100});
    r.text("上海", {500, 100}, style, 0, 0);
    r.capture(temp / "pixel.png");
    r.present();
    const auto name = (temp / "pixel.png").u8string();
    std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> image(
        SDL_LoadPNG(std::string(name.begin(), name.end()).c_str()), SDL_DestroySurface);
    check(image && image->w > 0, "PNG capture");
    Uint8 red, green, blue, alpha;
    const int x = 140 * image->w / canvas.width, y = 140 * image->h / canvas.height;
    check(SDL_ReadSurfacePixel(image.get(), x, y, &red, &green, &blue, &alpha) &&
          std::abs(int(red) - 127) < 3 && green < 2 && std::abs(int(blue) - 128) < 3,
          "Incorrect layer order or alpha");
    r.unloadImage("portrait");
    bool missing = false;
    try { r.imageSize("portrait"); } catch (const std::runtime_error&) { missing = true; }
    check(missing, "Image not unloaded");
}

void testAudio(const fs::path& assets) {
    be::AudioPlayer audio;
    if (!audio.available()) {
        check(!audio.play(be::Channel::Voice, assets / "bell.wav"), "Audio fallback");
        return;
    }
    check(audio.play(be::Channel::Music, assets / "tide.wav", true), "Music stream");
    check(audio.play(be::Channel::Voice, assets / "bell.wav"), "Voice stream");
    check(audio.play(be::Channel::Effect, assets / "bell.wav"), "Effect stream");
    check(!audio.play(be::Channel::Effect, assets / "absent.wav"), "Missing sound accepted");
    audio.volume(be::Channel::Voice, .3f);
    audio.mute(true);
    audio.stop(be::Channel::Voice);
    check(audio.playing(be::Channel::Music) && !audio.playing(be::Channel::Voice), "Channels coupled");
}

void play(const fs::path& captures) {
    be::VideoSystem video;
    be::Window window("Tide tests", canvas);
    be::Renderer2D r(window, canvas);
    Scratch data;
    auto assets = utf8(SDL_GetBasePath()) / "Tide";
    testRenderer(r, assets, data.root);
    testAudio(assets);
    auto script = data.root / "Tide.vn";
    fs::copy_file(assets / "Tide.vn", script);
    Game game(r, assets, script, data.root, true);
    const auto& story = game.story();
    if (!captures.empty()) fs::create_directories(captures);
    auto frame = [&](const char* name) {
        game.draw();
        if (!captures.empty()) r.capture(captures / name);
        r.present();
    };
    auto wait = [&] {
        for (int i = 0; i < 120; ++i) game.tick(.25f);
    };

    game.tick(.18f);
    frame("typing.png");
    game.pointer({580, 525}, true);
    check(story.current().id == "letter", "First click skipped a partial line");
    game.tick(1);
    frame("day.png");
    game.key(SDLK_A);
    wait();
    check(story.current().id == "question" && story.history().size() == 5, "Auto passed a choice");
    frame("choice.png");
    game.pointer({1055, 670}, true);
    game.pointer({500, 358}, true);
    check(fs::exists(data.root / "slot2.sav"), "Save selection");
    game.key(SDLK_F5);
    game.key(SDLK_F5);
    const auto fork = story.snapshot();
    game.key(SDLK_1);
    check(story.current().id == "open" && story.stage().portraits[2].empty(), "Choice 1");
    game.tick(3);
    game.key(SDLK_RETURN);
    game.tick(3);
    game.key(SDLK_RETURN);
    game.tick(3);
    check(story.stage().portraits[2] == "smile", "Expression change");
    frame("smile.png");
    game.key(SDLK_RETURN);
    game.tick(3);
    check(story.current().id == "depart" && story.stage().background == "dusk", "First ending");
    frame("dusk.png");
    game.key(SDLK_H);
    game.wheel(1);
    frame("history.png");
    game.back();
    game.pointer({1142, 668}, true);
    frame("load.png");
    game.key(SDLK_DOWN);
    game.key(SDLK_RETURN);
    check(story.snapshot() == fork && story.stage().portraits[2] == "xia" &&
          story.stage().background == "coast", "Saved route or stage lost");
    game.pointer({291, 329}, true);
    check(story.current().id == "reply", "Pointer choice 2");
    game.key(SDLK_S);
    wait();
    check(story.current().id == "home" && story.current().terminal(), "Second ending");
    game.key(SDLK_RETURN);
    game.key(SDLK_S);
    wait();
    check(story.snapshot() == fork, "Skip passed a choice");
    game.key(SDLK_DOWN);
    game.key(SDLK_SPACE);
    check(story.current().id == "reply", "Keyboard choice");
    game.key(SDLK_F9);
    check(story.snapshot() == fork, "Quick load");
    std::ofstream(data.root / "slot1.sav") << "bVN1 tide 2 letter home";
    game.key(SDLK_F9);
    check(story.snapshot() == fork, "Corrupt slot replaced progress");

    std::ofstream(script) << "story tide\n[letter]\n| incomplete\n-> invalid\n";
    game.key(SDLK_F6);
    check(story.snapshot() == fork, "Bad script replaced live state");
    std::ifstream in(assets / "Tide.vn");
    std::string source((std::istreambuf_iterator<char>(in)), {});
    const auto pos = source.find("要是里面");
    check(pos != std::string::npos, "Missing test dialogue");
    source.replace(pos, std::string("要是").size(), "如果");
    const auto stamp = fs::last_write_time(script);
    std::ofstream(script) << source;
    fs::last_write_time(script, stamp + std::chrono::seconds(2));
    game.tick(.5f);
    check(story.snapshot() == fork && story.current().text.starts_with("如果"), "Live script reload");
    game.key(SDLK_TAB);
    frame("hidden.png");
    game.back();

    check(SDL_SetWindowSize(window.handle(), 1024, 768), "Resize");
    SDL_SyncWindow(window.handle());
    SDL_PumpEvents();
    game.tick(3);
    frame("letterbox.png");
    auto center = r.fromWindow(512, 384);
    check(std::abs(center.x - 640) < 1 && std::abs(center.y - 360) < 1 &&
          r.fromWindow(100, 12).y < 0, "Letterbox mouse coordinates");
    game.pointer(r.fromWindow(100, 12), true);
    check(story.snapshot() == fork, "Clicked through a black bar");
}
} // namespace

int main(int argc, char** argv) {
    try {
        play(argc > 1 ? utf8(argv[1]) : fs::path{});
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "Tide test failed: %s\n", e.what());
        return 1;
    }
}
