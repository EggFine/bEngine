#include "Modules/BuildingKit/Pieces.hpp"

#include <algorithm>
#include <cmath>

// What makes the front of a public building: the steps and the porch before
// its door, and the ribs up its walls.
namespace be::building::kit {
namespace {

const glm::vec3 X{1, 0, 0}, Y{0, 1, 0}, Z{0, 0, 1};
enum Kind : int32_t { PierPiece = 100, StepsPiece, PorchPiece };
inline constexpr uint32_t Sides = Builder::Left | Builder::Right | Builder::Front;

} // namespace

uint32_t pier(Library& library, int32_t width, int32_t depth, int32_t height) {
    return library.shape({PierPiece, width, depth, height}, [&](Builder& b) {
        const float w = metres(width) * .5f, d = metres(depth), h = metres(height);
        b.tint = glm::vec3(1.32f, 1.32f, 1.3f); // Paler than the wall, so they show from afar.
        // It stands over the roof's edge, where its back shows too.
        b.box(Surface::Facade, {-w, 0, 0}, {w, h, d}, Builder::All & ~uint32_t(Builder::Bottom));
        b.same(NearError);
        b.plainer(FarError);
        b.box(Surface::Facade, {-w, 0, 0}, {w, h, d}, Sides);
    });
}

uint32_t steps(Library& library, int32_t width, int32_t depth, int32_t height, int32_t footing) {
    return library.shape({StepsPiece, width, depth, height, footing}, [&](Builder& b) {
        const float w = metres(width) * .5f, tread = metres(Tread), foot = -metres(height + footing);
        const int count = std::max(1, height / 150);
        const float rise = metres(height) / float(count);
        for (int k = 0; k < count; ++k) {
            // The landing first, then a tread before each riser but the last.
            const float y = -rise * float(k), far = metres(depth) - tread * float(count - 1 - k), near = k ? far - tread : 0.f;
            if (far - near < .01f) continue;
            b.quad(Surface::FloorStair, {-w, y, far}, X, -Z, w * 2, far - near);
            b.box(Surface::Concrete, {-w, k + 1 < count ? y - rise : foot, near}, {w, y, far}, Builder::Front);
            b.box(Surface::Concrete, {-w, foot, near}, {w, y, far}, Builder::Left | Builder::Right);
        }
        b.same(NearError);
        b.plainer(FarError);
        const float d = metres(depth);
        b.quad(Surface::FloorStair, {-w, 0, d}, X, -Z, w * 2, d);
        b.box(Surface::Concrete, {-w, foot, 0}, {w, 0, d}, Sides);
    });
}

uint32_t porch(Library& library, uint8_t kind, int32_t width, int32_t depth, int32_t height) {
    return library.shape({PorchPiece, kind, width, depth, height}, [&](Builder& b) {
        const float w = metres(width) * .5f, d = metres(depth), h = metres(height);
        if (kind == style::Hung) {
            // A flat box of metal and glass, held by rods from the wall above.
            const float t = .22f, y = h - .9f;
            const uint32_t open = Builder::All & ~uint32_t(Builder::Back);
            b.box(Surface::Steel, {-w, y, d - .16f}, {w, y + t, d}, Builder::All);
            for (const float s : {-1.f, 1.f}) b.box(Surface::Steel, {s > 0 ? w - .16f : -w, y, 0}, {s > 0 ? w : -w + .16f, y + t, d - .16f}, Builder::Left | Builder::Right | Builder::Top | Builder::Bottom);
            const int bays = std::max(1, int(std::lround(w * 2 / 1.6f)));
            for (int k = 1; k < bays; ++k) {
                const float x = -w + 2 * w * float(k) / float(bays);
                b.box(Surface::Steel, {x - .04f, y + .03f, 0}, {x + .04f, y + t - .02f, d - .16f}, Builder::Left | Builder::Right | Builder::Bottom);
            }
            b.quad(Surface::Pane, {-w + .16f, y + t - .02f, d - .16f}, X, -Z, w * 2 - .32f, d - .16f);
            b.quad(Surface::Pane, {-w + .16f, y + t - .03f, 0}, X, Z, w * 2 - .32f, d - .16f);
            b.solid = false;
            for (const float s : {-1.f, -.34f, .34f, 1.f}) b.bar(Surface::Steel, {s * (w - .2f), h - .04f, .02f}, {s * (w - .2f), y + t, d * .8f}, .05f, .05f);
            b.same(NearError);
            b.plainer(FarError);
            b.box(Surface::Steel, {-w, y, 0}, {w, y + t, d}, open & ~uint32_t(Builder::Bottom));
            b.quad(Surface::Pane, {-w, y, 0}, X, Z, w * 2, d);
            return;
        }
        // Columns under a deep beam, and a coping round the flat roof on it.
        const float beam = .75f, side = .5f, in = .15f;
        const int count = w * 2 > 6.5f ? 4 : 2;
        const auto roof = [&](uint32_t faces) {
            b.box(Surface::Facade, {-w, h - beam, 0}, {w, h - .12f, d}, faces);
            b.box(Surface::Concrete, {-w - .06f, h - .12f, 0}, {w + .06f, h, d + .06f}, Builder::All & ~uint32_t(Builder::Back));
        };
        roof(Sides | Builder::Bottom);
        for (int k = 0; k < count; ++k) {
            const float x = -w + in + side * .5f + (2 * (w - in) - side) * float(k) / float(count - 1);
            b.box(Surface::Facade, {x - side * .5f, .12f, d - in - side}, {x + side * .5f, h - beam, d - in}, Sides | Builder::Back);
            b.box(Surface::Plinth, {x - side * .5f - .05f, 0, d - in - side - .05f}, {x + side * .5f + .05f, .12f, d - in + .05f}, Builder::All & ~uint32_t(Builder::Bottom));
        }
        b.same(NearError);
        b.plainer(FarError);
        b.box(Surface::Facade, {-w, h - beam, 0}, {w, h, d}, Sides | Builder::Bottom);
        b.quad(Surface::Concrete, {-w, h, d}, X, -Z, w * 2, d);
        for (int k = 0; k < count; ++k) {
            const float x = -w + in + side * .5f + (2 * (w - in) - side) * float(k) / float(count - 1);
            b.box(Surface::Facade, {x - side * .5f, 0, d - in - side}, {x + side * .5f, h - beam, d - in}, Sides);
        }
    });
}

} // namespace be::building::kit
