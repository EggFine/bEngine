#include "Modules/BuildingKit/Pieces.hpp"

#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>

// Outdoor units and solar heaters, as every household bought them and as the
// years have left them. The damaged ones are the same pieces moved or left out.
namespace be::building::kit {
namespace {

const glm::vec3 X{1, 0, 0}, Y{0, 1, 0}, Z{0, 0, 1};
enum Kind : int32_t { HungPiece = 140, WreckPiece, CollectorPiece };

// Draws in a frame of its own, so that things can hang crooked or lie about.
struct Tilted {
    Builder& b;
    glm::mat3 turn{1};
    glm::vec3 at{};

    glm::vec3 to(glm::vec3 p) const { return at + turn * p; }
    void quad(Surface s, glm::vec3 c, glm::vec3 right, glm::vec3 up, float w, float h) const {
        b.quad(s, to(c), turn * right, turn * up, w, h);
    }
    void rod(Surface s, glm::vec3 p, glm::vec3 q, float r, int sides, bool ends = false) const { b.rod(s, to(p), to(q), r, sides, ends); }
    void box(Surface s, glm::vec3 lo, glm::vec3 hi, uint32_t sides = Builder::All) const {
        const glm::vec3 d = hi - lo;
        if (sides & Builder::Front) quad(s, {lo.x, lo.y, hi.z}, X, Y, d.x, d.y);
        if (sides & Builder::Back) quad(s, {hi.x, lo.y, lo.z}, -X, Y, d.x, d.y);
        if (sides & Builder::Right) quad(s, {hi.x, lo.y, hi.z}, -Z, Y, d.z, d.y);
        if (sides & Builder::Left) quad(s, lo, Z, Y, d.z, d.y);
        if (sides & Builder::Top) quad(s, {lo.x, hi.y, hi.z}, X, -Z, d.x, d.z);
        if (sides & Builder::Bottom) quad(s, lo, X, Z, d.x, d.z);
    }
    // A flat round plate facing +Z.
    void disc(Surface s, glm::vec3 c, float r, int sides) const {
        const auto p = [&](int k) {
            const float t = (float(k) + .5f) * 6.2831853f / float(sides);
            return to(c + X * (std::cos(t) * r) + Y * (std::sin(t) * r));
        };
        for (int k = 1; k + 1 < sides; k += 2) b.face(s, p(0), p(k), p(k + 1), p(std::min(k + 2, sides - 1)), turn * X);
    }
};

struct Unit {
    float w, h, z0, z1; // Its casing, the back and the front.
    int brand, age;
    uint8_t wear;
    glm::vec3 enamel() const {
        constexpr glm::vec3 of[] = {{1.18f, 1.19f, 1.2f}, {1.02f, 1.0f, .93f}, {.98f, .88f, .66f}, {.86f, .74f, .52f}};
        return of[age];
    }
};
const glm::vec3 Rust{.40f, .235f, .145f}, Dark{.55f, .55f, .55f};

void fan(const Tilted& t, const Unit& u, glm::vec3 c, float r, int level) {
    Builder& b = t.b;
    b.tint = glm::vec3(1);
    const bool grille=u.wear==wear::Hung||u.wear==wear::Sagging;
    t.disc(Surface::Pane,c,r,level?10:24);
    if(level&&grille)return;
    // Swept blades behind the cage. The stripped machine still has its
    // impeller and hub, now visible through the absent cover.
    const int blades=u.brand==2?4:3;
    const auto radial=[](float a){return X*std::cos(a)+Y*std::sin(a);};
    for(int k=0;k<blades;++k){
        const float a=.75f*u.brand+.38f*u.age+6.283185f*k/blades;
        const int steps=level?2:5;
        const auto corner=[&](float u,float s){
            const float angle=a+u*u*.72f+s*(.29f+.183f*u);
            return t.to(c+radial(angle)*(r*(.15f+u*(.78f-.035f*s)))+Z*(.009f+.005f*s));
        };
        for(int j=0;j<steps;++j){
            const float a0=float(j)/steps,a1=float(j+1)/steps;
            b.tint=(grille?glm::vec3(.21f,.226f,.229f):Dark)*(.62f+.38f*a1);
            b.face(Surface::Appliance,corner(a0,-1),corner(a1,-1),corner(a1,1),corner(a0,1),t.turn*radial(a));
        }
    }
    b.tint=u.age>1?Rust:Dark;
    t.disc(Surface::Appliance,c+Z*.016f,r*.22f,12);
    if(level)return;
    const auto hoop=[&](float radius,float thick,float z){
        const float step=6.2831853f/22;
        for(int i=0;i<22;++i){
            const auto a=radial(step*i),p=radial(step*(i+1));
            const auto centre=c+Z*z;
            b.face(Surface::Appliance,t.to(centre+a*radius),t.to(centre+p*radius),
                   t.to(centre+p*(radius-thick)),t.to(centre+a*(radius-thick)),t.turn*glm::normalize(p-a));
        }
    };
    b.tint=grille?u.enamel()*.75f:Rust;
    hoop(r*1.027f,.009f,.016f);
    if(!grille){
        b.tint=glm::vec3(.103f);
        t.disc(Surface::Appliance,c+Z*.019f,.018f,8);
        return;
    }
    b.tint = u.enamel();
    if (u.brand == 1) { // A square guard of slats.
        for (int k = 0; k < 8; ++k) t.quad(Surface::Appliance, c + glm::vec3(-r, -r + (float(k) + .3f) * r * .25f, .012f), X, Y, r * 2, r * .07f);
        t.quad(Surface::Appliance, c + glm::vec3(-.012f, -r, .013f), X, Y, .024f, r * 2);
    } else {
        for(float size:{.34f,.51f,.67f,.81f,.94f})hoop(r*size,.004f,.024f);
        for (int k = 0; k < 6; ++k) {
            const float a = float(k) * 3.1415927f / 6.f;
            const glm::vec3 reach = X * (std::cos(a) * r) + Y * (std::sin(a) * r), side = glm::cross(Z, reach) * .012f, m = c + Z * .025f;
            b.face(Surface::Appliance, t.to(m - reach + side), t.to(m - reach - side), t.to(m + reach - side), t.to(m + reach + side), t.turn * glm::normalize(reach));
        }
    }
    t.disc(Surface::Appliance,c+Z*.028f,r*.22f,12);
}

// The unit without its brackets. Level 2 is only its outline.
void body(const Tilted& t, const Unit& u, int level) {
    Builder& b = t.b;
    const float side = u.brand == 2 ? 1.f : -1.f, r = std::min(u.h * .42f, u.w * .3f); // One maker has the fan on the right.
    const glm::vec3 c{side * u.w * .1f, u.h * .5f, u.z1 + .003f};
    if (u.wear != wear::Stripped) {
        b.tint = u.enamel();
        t.box(Surface::Appliance, {-u.w * .5f, .03f, u.z0}, {u.w * .5f, u.h, u.z1}, level > 1 ? Builder::Left | Builder::Right | Builder::Front : Builder::All);
        if (level > 1) return;
        fan(t, u, c, r, level);
        if (level) return;
        const float decal=-side*u.w*.365f;
        b.tint=u.brand%2?glm::vec3(.054f,.17f,.252f):glm::vec3(.34f,.051f,.032f);
        t.quad(Surface::Appliance,{decal-.051f,u.h-.105f,u.z1+.004f},X,Y,.102f,.044f);
        b.tint=u.enamel()*.84f;
        for(int i=0;i<3;++i)t.quad(Surface::Appliance,{decal-.043f,u.h-.096f+.01f*i,u.z1+.005f},X,Y,.077f-.015f*i,.004f);
        b.tint=u.age>1?Rust:Dark;
        for(float edge:{-.462f,.462f})for(float y:{.065f,u.h-.036f})
            t.disc(Surface::Appliance,{u.w*edge,y,u.z1+.003f},.007f,6);
        b.tint = glm::vec3(1);
        t.quad(Surface::Pane, {-side * u.w * .27f, .06f, u.z1 + .002f}, X, Y, .006f, u.h - .09f);
        for (int k = 0; k < 5; ++k) t.quad(Surface::Pane, {u.w * .5f + .002f, .12f + float(k) * .06f, u.z1 - .05f}, -Z, Y, u.z1 - u.z0 - .1f, .02f);
        if (u.age < 2) return;
        // Rust creeps up from the foot and runs down from the screws.
        b.tint = Rust;
        t.quad(Surface::Appliance, {-u.w * .5f, .03f, u.z1 + .0015f}, X, Y, u.w, .018f * float(u.age));
        t.quad(Surface::Appliance, {u.w * .5f + .0015f, .03f, u.z1}, -Z, Y, u.z1 - u.z0, .018f * float(u.age));
        for (const float x : {-.46f, .23f, .44f}) t.quad(Surface::Appliance, {x * u.w, u.h * (x < 0 ? .5f : .62f), u.z1 + .0015f}, X, Y, .013f, u.h * (x < 0 ? .46f : .34f));
        return;
    }
    // The sheets are gone: a coil behind and round one side, the compressor, the fan on its post.
    const float deep = .035f;
    b.tint = {.62f, .63f, .62f};
    t.box(Surface::Steel, {-u.w * .5f, .05f, u.z0}, {u.w * .5f, u.h - .03f, u.z0 + deep});
    t.box(Surface::Steel, {-u.w * .5f, .05f, u.z0}, {-u.w * .5f + deep, u.h - .03f, u.z1 - .03f});
    b.tint = u.age > 1 ? Rust : u.enamel();
    t.box(Surface::Appliance, {-u.w * .5f, .03f, u.z0}, {u.w * .5f, .06f, u.z1});
    if (level > 1) return;
    b.tint = Dark * .4f;
    t.rod(Surface::Appliance, {u.w * .33f, .06f, (u.z0 + u.z1) * .5f}, {u.w * .33f, u.h * .55f, (u.z0 + u.z1) * .5f}, .075f, level ? 5 : 10, true);
    if (level) return;
    b.tint = glm::vec3(1);
    for (int k = 0; k < 12; ++k) t.quad(Surface::Pane, {-u.w * .5f + (float(k) + 1) * u.w / 13.f, .06f, u.z0 + deep + .001f}, X, Y, .008f, u.h - .1f);
    b.tint = Dark;
    t.box(Surface::Steel, {-u.w * .1f - .02f, .06f, u.z0 + deep}, {-u.w * .1f + .02f, u.h, u.z0 + deep + .03f});
    fan(t, u, {-u.w * .1f, u.h * .5f, u.z1 - .1f}, r * .8f, 1);
    b.tint = {1.0f, .55f, .32f}; // Copper, bent where someone pulled at it.
    t.rod(Surface::Steel, {u.w * .33f, u.h * .55f, .2f}, {u.w * .2f, u.h * .8f, .16f}, .009f, 4);
    t.rod(Surface::Steel, {u.w * .2f, u.h * .8f, .16f}, {u.w * .44f, u.h * .7f, .3f}, .009f, 4);
}

void bracket(Builder& b, float x, float d, bool snapped, int level) {
    b.tint = glm::vec3(1);
    if (!level) b.box(Surface::Grille, {x - .02f, -.28f, 0}, {x + .02f, snapped ? .02f : 0.f, .03f}, Builder::All & ~uint32_t(Builder::Back));
    if (snapped) { // Its arm hangs from what is left of the weld.
        b.bar(Surface::Grille, {x, -.26f, .03f}, {x + .05f, -.26f - d * .7f, .09f}, .03f, .03f);
        return;
    }
    b.box(Surface::Grille, {x - .02f, 0, 0}, {x + .02f, .03f, d - .02f});
    if (!level) b.bar(Surface::Grille, {x, -.25f, .015f}, {x, 0, d * .8f}, .025f, .025f);
}

// The pipes to the room: straight up, or in the loop the fitter was too lazy to cut.
// They come out on the right, or with `left` on the other side.
void pipes(Builder& b, const Unit& u, bool cut, bool left, int sides) {
    const float x = u.w * .5f + .05f;
    b.tint = u.age > 1 ? glm::vec3(.92f, .84f, .66f) : glm::vec3(1);
    const auto run = [&](std::initializer_list<glm::vec3> line) {
        const glm::vec3 side{left ? -1.f : 1.f, 1, 1};
        for (auto p = line.begin(); p + 1 != line.end(); ++p) b.rod(Surface::Pipe, *p * side, *(p + 1) * side, .027f, sides, true);
    };
    if (cut) run({{x, u.h + .12f, .03f}, {x, .3f, .03f}, {x + .05f, .02f, .07f}, {x - .06f, -.12f, .16f}}); // It dangles.
    // Every size was hung by somebody else.
    else if (const int way = (u.brand + int(std::lround(u.w * 50))) % 3; way == 2)
        run({{x - .07f, .14f, u.z0 + .06f}, {x + .01f, -.05f, .06f}, {x - .14f, -.3f, .05f}, {x + .09f, -.35f, .04f}, {x + .15f, .08f, .03f}, {x + .02f, u.h + .2f, .03f}});
    else if (way == 1) run({{x - .07f, .14f, u.z0 + .06f}, {x + .02f, -.1f, .06f}, {x + .17f, -.13f, .03f}, {x + .22f, .2f, .03f}, {x + .06f, u.h + .16f, .03f}});
    else run({{x - .07f, .14f, u.z0 + .06f}, {x, .13f, .03f}, {x, u.h + .12f, .03f}});
}

} // namespace

uint32_t hung(Library& library, uint8_t make, uint8_t wear, int32_t width, int32_t height, int32_t depth, bool left) {
    return library.shape({HungPiece, make, wear, width, height, depth, left}, [&](Builder& b) {
        const float d = metres(depth), low = metres(width) * .32f;
        const Unit u{metres(width), metres(height), .09f, d, make & 3, make >> 2 & 3, wear};
        const bool snapped = wear == wear::Sagging, gone = wear == wear::Taken;
        Tilted t{b};
        if (snapped) { // Round the arm that still holds, and out a little.
            t.turn = glm::mat3(glm::rotate(glm::rotate(glm::mat4(1), .27f, Z), .1f, X));
            t.at = glm::vec3(low, 0, 0) - t.turn * glm::vec3(low, 0, 0) + glm::vec3(0, .02f, .03f);
        }
        else if (u.age == 3) t.turn = glm::mat3(glm::rotate(glm::mat4(1), u.brand == 1 ? .05f : -.045f, Z)); // The feet have worked loose.
        if (gone) for (const float x : {-low, low}) b.stop({x - .02f, -.28f, 0}, {x + .02f, .03f, d});
        else b.stop({-u.w * .5f, snapped ? -.2f : 0.f, 0}, {u.w * .5f, u.h, d});
        b.solid = false;
        for (int level = 0; level < 3; ++level) {
            if (level) b.plainer(level == 1 ? NearError : BarError);
            if (!gone) body(t, u, level);
            if (level < 2 || gone) {
                bracket(b, -low, d, snapped, level);
                bracket(b, low, d, false, level);
            }
            if (level < 2) pipes(b, u, gone, left, level ? 3 : 6);
        }
        b.tint = glm::vec3(1);
    });
}

uint32_t wreck(Library& library, uint8_t make, uint8_t wear, int32_t width, int32_t depth, int32_t height) {
    return library.shape({WreckPiece, make, wear, width, depth, height}, [&](Builder& b) {
        // On its back, one end up on its own bent foot. The box is as deep as the unit was high.
        const float w = metres(width), h = metres(depth) - .06f, d = metres(height) + .02f;
        const Unit u{w, h, .09f, d, make & 3, make >> 2 & 3, wear == wear::Stripped ? wear::Stripped : wear::Unguarded};
        const float yaw = (make & 1 ? 1.f : -1.f) * (.16f + .08f * float(make >> 2 & 3));
        Tilted t{b};
        t.turn = glm::mat3(glm::rotate(glm::rotate(glm::rotate(glm::mat4(1), yaw, Y), .11f, Z), -1.5707963f + .1f, X));
        t.at = {0, 0, h};
        float least = 1e9f;
        for (int k = 0; k < 8; ++k) least = std::min(least, t.to({k & 1 ? w * .5f : -w * .5f, k & 2 ? h : .03f, k & 4 ? u.z0 : u.z1}).y);
        t.at.y = -least - .015f;
        b.stop({-w * .5f, 0, 0}, {w * .5f, d - u.z0, h});
        b.solid = false;
        for (int level = 0; level < 3; ++level) {
            if (level) b.plainer(level == 1 ? NearError : BarError);
            body(t, u, level);
        }
        b.tint = glm::vec3(1);
    });
}

uint32_t heater(Library& library, uint8_t make, uint8_t wear, int32_t width, int32_t depth, int32_t height) {
    return library.shape({CollectorPiece, make, wear, width, depth, height}, [&](Builder& b) {
        // As solar(): glass tubes sloping down towards +Z from a drum along the top, the box centred.
        const bool down = wear == wear::Toppled, dry = wear == wear::Drained;
        const float w = metres(width) * .5f, d = metres(depth) * .5f, r = .23f, h = down ? 2 * r + .02f : metres(height);
        const glm::vec3 top{0, down ? .1f : h - 2 * r + .05f, -d + 2 * r}, foot{0, down ? .06f : .18f, d - .05f}, run = foot - top;
        const float length = glm::length(run);
        const glm::vec3 fall = run / length, out = glm::normalize(glm::cross(X, -fall));
        const int age = make >> 2 & 3;
        const glm::vec3 metal = age > 1 ? glm::vec3(.95f, .82f, .66f) : glm::vec3(1.1f);
        // Which of nine pairs of tubes are left. Hail takes some, a fall most of them.
        constexpr uint32_t hail[] = {0b101100111, 0b111010001, 0b011111010, 0b110001101}, wrecked[] = {0b000100110, 0b010000001, 0b001100000, 0b100010010};
        const uint32_t left = wear == wear::Standing ? 0x1ff : wear == wear::Cracked ? hail[make & 3] : wrecked[make & 3];
        const auto tubes = [&](int level) {
            b.tint = glm::vec3(1);
            for (int k = 0; k < (level ? 9 : 18); ++k) {
                const int pair = level ? k : k / 2;
                if (!(left >> pair & 1)) continue;
                const float pitch = (w * 2 - .2f) / (level ? 9.f : 18.f), size = pitch * .62f;
                const glm::vec3 x = X * (-w + .1f + (float(k) + .5f) * pitch);
                // One of a pair has often broken off halfway.
                const float whole = wear != wear::Standing && !level && (k * 7 + make) % 5 == 0 ? .45f : 1.f;
                if (level) b.quad(Surface::Collector, x - X * size * .5f + foot, X, -fall, size, length);
                else b.rod(Surface::Collector, x + top + run * whole, x + top, size * .5f, 6);
            }
        };
        if (!dry) b.stop({-w, h - 2 * r, -d}, {w, h, -d + 2 * r});
        b.stop(top - X * w, X, fall, w * 2, length, down ? .05f : .08f);
        b.solid = false;
        for (int level = 0; level < 3; ++level) {
            if (level) b.plainer(level == 1 ? NearError : FarError);
            b.tint = metal;
            const float askew = down ? .16f : 0;
            if (!dry) b.rod(Surface::Steel, {-w, h - r, -d + r + askew}, {w, h - r, -d + r - askew * .5f}, r, level ? 8 : 16, true);
            // The bright sheet behind the tubes.
            b.tint = age > 1 ? glm::vec3(.8f, .7f, .55f) : glm::vec3(1);
            b.quad(Surface::Appliance, foot - X * (w - .08f) - out * .05f, X, -fall, w * 2 - .16f, length);
            tubes(std::min(level, 1));
            if (level) continue;
            b.tint = glm::vec3(1);
            for (const float s : {-1.f, 1.f}) {
                const glm::vec3 x = X * s * (w - .06f);
                b.bar(Surface::Grille, x + foot - Y * .06f, x + top - Y * .06f, .03f, .03f);
                if (down) { // The legs folded under it.
                    b.bar(Surface::Grille, x + glm::vec3(0, .02f, -d + .1f), x + glm::vec3(-s * .7f, .05f, -d + .75f), .03f, .03f);
                    continue;
                }
                b.box(Surface::Grille, x + glm::vec3(-.015f, 0, -d + r - .015f), x + glm::vec3(.015f, h - 2 * r, -d + r + .015f), Builder::Left | Builder::Right | Builder::Front | Builder::Back);
                b.box(Surface::Grille, x + glm::vec3(-.015f, 0, -d + r), x + glm::vec3(.015f, .03f, d - .05f));
            }
            if (dry) { // The cradle the drum lay in, and the pipe that fed it.
                b.box(Surface::Grille, {-w + .06f, h - 2 * r - .03f, -d + r - .015f}, {w - .06f, h - 2 * r, -d + r + .015f});
                b.tint = metal;
                b.rod(Surface::Pipe, {w - .2f, 0, -d + .1f}, {w - .24f, h - .5f, -d + .16f}, .014f, 5, true);
            }
        }
        b.tint = glm::vec3(1);
    });
}

} // namespace be::building::kit
