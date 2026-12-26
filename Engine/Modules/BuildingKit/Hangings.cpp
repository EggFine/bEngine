#include "Modules/BuildingKit/Joinery.hpp"
#include "Modules/BuildingKit/Pieces.hpp"

#include "Core/Deterministic.hpp"
#include "Modules/Building/Space.hpp"

#include <algorithm>
#include <cmath>
#include <span>

namespace be::building::kit {
namespace {
using B = Builder;
enum Kind : int32_t { HangingPiece = 90 };
enum class Hung : int32_t { Calendar, Picture, Scroll, Certificates, Clock, Mirror, Blessing, Photographs, Poster, Notices, Banner };
constexpr int Makes = 4;

struct Size {
    int32_t width, height, middle; // Millimetres; the middle above the floor.
};
Size sizeOf(Hung h, int make) {
    switch (h) {
    case Hung::Calendar: return {400, 620, 1550};
    case Hung::Picture: return {make % 2 ? 1300 : 900, make % 2 ? 700 : 600, 1750};
    case Hung::Scroll: return {520, 1300, 1650};
    case Hung::Certificates: return {make % 2 ? 1420 : 940, make > 1 ? 680 : 320, 1750};
    case Hung::Clock: return {320, 320, 2100};
    case Hung::Mirror: return {420, 580, 1550};
    case Hung::Blessing: return {620, 620, 1650};
    case Hung::Photographs: return {900, 640, 1650};
    case Hung::Poster: return {540, 780, 1600};
    case Hung::Notices: return {1400, 900, 1550};
    default: return {560, 860, 1750};
    }
}

Stuff sheet(glm::vec3 c) { return {Surface::Board, c}; }
Stuff faded(Stuff s, float by) { return {s.surface, s.tint * by}; }
const Stuff white = sheet({.52f, .51f, .47f}), red = sheet({.40f, .045f, .035f}), gold = sheet({.52f, .36f, .10f}), ink = sheet({.035f, .033f, .033f}),
            cream = sheet({.47f, .41f, .29f});

// Flat things in layers, each a little before the last. They stand about the origin with their back at z = 0.
struct Pasted {
    Bench& k;
    float z = .003f;
    void flat(Stuff s, float x0, float y0, float x1, float y1) { k.board(s, {x0, y0, z}, {x1, y1, z + .0012f}, B::Front); }
    void next() { z += .0014f; }
    void frame(Stuff s, float w, float h, float wide, float deep) {
        k.board(s, {-w, -h, 0}, {w, -h + wide, deep});
        k.board(s, {-w, h - wide, 0}, {w, h, deep});
        k.board(s, {-w, -h + wide, 0}, {-w + wide, h - wide, deep});
        k.board(s, {w - wide, -h + wide, 0}, {w, h - wide, deep});
    }
};

// Water, hills and a sky, as they hung in every other home.
void scenery(Pasted& p, float x0, float y0, float x1, float y1, int make) {
    static constexpr glm::vec3 skies[] = {{.30f, .38f, .40f}, {.44f, .36f, .24f}, {.40f, .40f, .37f}, {.24f, .34f, .42f}};
    static constexpr glm::vec3 lands[] = {{.075f, .13f, .07f}, {.14f, .10f, .055f}, {.10f, .105f, .10f}, {.06f, .12f, .085f}};
    const float w = x1 - x0, h = y1 - y0;
    // Tinted prints: mist on the river, successive ridges and a paper sun.
    // All shapes live on the print, inside the same frame at every detail level.
    using V=glm::vec3;
    constexpr V face{0,0,1},right{1,0,0};
    auto& b=p.k.b;
    const auto at=[&](float u,float v){return V(x0+w*u,y0+h*v,p.z);};
    const auto strip=[&](V a,V c,V d,V e,V low,V high){
        b.soft(Surface::Cloth,{a,c,d,e},{face,face,face,face},right,{low,low,high,high});
    };
    const V haze=glm::mix(skies[make],cream.tint,.67f);
    const float phase=1.45f*float(make);
    const float sun=make%2?.68f:.29f;
    strip(at(0,0),at(1,0),at(1,1),at(0,1),haze*1.41f,skies[make]*.65f);
    p.next();
    const float radius=.077f*std::min(w,h);
    const auto disc=at(sun,.742f);
    b.tint=V(.79f,.46f,.194f);
    for(int i=0;i<16;++i){
        const auto arc=[&](int k){
            const float a=float(k)*.3926991f;
            return disc+radius*V(std::cos(a),std::sin(a),0);
        };
        b.face(Surface::Board,disc,arc(i),arc(i+1),arc(i+1),right);
    }
    p.next();
    for(int ridge=0;ridge<3;++ridge){
        const float t=float(ridge);
        const auto crest=[&](float u){
            const float top=.577f-.123f*t+.111f*std::sin(7*u+phase+2*t)
                +.049f*std::sin(17*u+1.3f*t+phase)+.023f*std::sin(52*u+5*t);
            return at(u,top);
        };
        const V tint=glm::mix(lands[make],skies[make],.65f-.29f*t);
        const int steps=p.k.level?11:38;
        for(int i=0;i<steps;++i){
            const float u=float(i)/float(steps),v=float(i+1)/float(steps);
            strip(at(u,0),at(v,0),crest(v),crest(u),haze,tint);
        }
        p.next();
    }
    strip(at(0,0),at(1,0),at(1,.214f),at(0,.214f),skies[make]*.55f,haze);
    if(!p.k.level){
        p.next();
        for(int i=0;i<6;++i){
            const float t=float(i),a=.05f+.025f*std::sin(5*t),v=.032f+.029f*t;
            b.tint=haze*1.23f;
            b.quad(Surface::Cloth,at(sun-a,v),right,{0,1,0},2*a*w,.008f*h);
        }
    }
}
// Somebody's face and shoulders, seen from across a room.
void portrait(Pasted& p, float x, float y, float size, int hue) {
    static constexpr glm::vec3 grounds[] = {{.20f, .27f, .33f}, {.38f, .08f, .06f}, {.34f, .33f, .31f}, {.17f, .25f, .16f}};
    p.flat(sheet(grounds[size_t(hue) % 4]), x - size * .4f, y - size * .5f, x + size * .4f, y + size * .5f);
    p.next();
    p.flat(sheet(grounds[size_t(hue + 1) % 4] * .7f), x - size * .28f, y - size * .5f, x + size * .28f, y - size * .14f);
    p.flat(ink, x - size * .14f, y - size * .02f, x + size * .14f, y + size * .3f);
    p.next();
    p.flat(sheet({.42f, .29f, .21f}), x - size * .11f, y - size * .16f, x + size * .11f, y + size * .2f);
}
void lines(Pasted& p, float x0, float x1, float top, float pitch, int count, Stuff s) { // Writing.
    if (p.k.level) return;
    for (int i = 0; i < count; ++i) p.flat(s, x0, top - pitch * float(i) - pitch * .4f, i + 1 == count ? x0 + (x1 - x0) * .55f : x1, top - pitch * float(i));
}

void draw(Bench& k, Hung kind, int v, glm::vec2 half) {
    Pasted p{k};
    const float w = half.x, h = half.y;
    switch (kind) {
    case Hung::Calendar: {
        k.board(faded(white, .9f), {-w, -h, 0}, {w, h, p.z});
        scenery(p, -w + .015f, -.02f, w - .015f, h - .05f, v);
        p.next();
        p.flat(red, -w, h - .045f, w, h);
        p.flat(red, -w + .02f, -.075f, w - .02f, -.035f);
        if (!k.level)
            for (int row = 0; row < 5; ++row)
                for (int day = 0; day < 7; ++day) {
                    const float x = -w + .035f + (2 * w - .07f) * (float(day) + .5f) / 7, y = -.11f - .036f * float(row);
                    p.flat(day % 6 ? ink : red, x - .009f, y - .012f, x + .009f, y + .006f);
                }
        break;
    }
    case Hung::Picture: {
        const Stuff wood = v < 2 ? timber(v * 2) : v == 2 ? gold : panelling(4);
        k.board(ink, {-w + .02f, -h + .02f, 0}, {w - .02f, h - .02f, p.z});
        p.flat(faded(cream,1.09f),-w+.036f,-h+.036f,w-.036f,h-.036f);
        p.next();
        scenery(p, -w + .074f, -h + .078f, w - .074f, h - .071f, v);
        p.frame(wood, w, h, .04f, .028f);
        if(!k.level){
            p.z=.029f;
            for(float y:{-h+.024f,h-.03f})p.flat(gold,-w+.024f,y,w-.024f,y+.006f);
            for(float x:{-w+.024f,w-.03f})p.flat(gold,x,-h+.024f,x+.006f,h-.024f);
        }
        break;
    }
    case Hung::Scroll: {
        k.board(cream, {-w, -h + .02f, 0}, {w, h - .02f, p.z});
        p.flat(faded(white, .92f), -w + .05f, -h + .17f, w - .05f, h - .2f);
        p.next();
        if (v % 2) { // Four large characters, brushed.
            for (int i = 0; i < 4; ++i) {
                const float y = h - .34f - .235f * float(i), s = .075f;
                p.flat(ink, -s, y + s * .5f, s, y + s * .75f);
                p.flat(ink, -s * .8f, y - s * .3f, s * .9f, y - s * .06f);
                p.flat(ink, i % 2 ? -s * .14f : -s * .62f, y - s, i % 2 ? s * .14f : -s * .36f, y + s);
                if (!k.level) p.flat(ink, s * .3f, y - s * .95f, s * .55f, y + s * .4f);
            }
            p.flat(red, w - .12f, -h + .2f, w - .075f, -h + .25f);
        } else {
            scenery(p, -w + .07f, -h + .2f, w - .07f, h - .26f, 2);
        }
        for (const float y : {-h + .02f, h - .02f}) k.rod(timber(2), {-w - .025f, y, .014f}, {w + .025f, y, .014f}, .014f, 8);
        break;
    }
    case Hung::Certificates: {
        const float cw = .22f, ch = .15f;
        const int across = int(std::lround(w * 2 / .48f)), down = h > .2f ? 2 : 1;
        for (int row = 0; row < down; ++row)
            for (int i = 0; i < across; ++i) {
                if (row && i == across - 1 && v == 3) continue;
                const float x = -w + .23f + .48f * float(i), y = h - .16f - .35f * float(row);
                p.z = .003f;
                k.board(gold, {x - cw, y - ch, 0}, {x + cw, y + ch, p.z});
                p.flat(cream, x - cw + .018f, y - ch + .018f, x + cw - .018f, y + ch - .018f);
                p.next();
                p.flat(red, x - .085f, y + .055f, x + .085f, y + .095f);
                lines(p, x - .15f, x + .15f, y + .03f, .026f, 4, ink);
                p.flat(red, x + .09f, y - .11f, x + .14f, y - .06f);
            }
        break;
    }
    case Hung::Clock: {
        const auto disc = [&](Stuff s, float r, float back, float front) { k.rod(s, {0, 0, back}, {0, 0, front}, r, k.level ? 10 : 24); };
        disc(v == 1 ? red : v == 2 ? timber(0) : ink, w, 0, .035f);
        disc(white, w - .02f, .034f, .037f);
        if (k.level) break;
        p.z = .038f;
        for (int i = 0; i < 12; ++i) {
            const float a = .5235988f * float(i), r = w - .042f, s = i % 3 ? .004f : .008f;
            p.flat(ink, std::cos(a) * r - s, std::sin(a) * r - s, std::cos(a) * r + s, std::sin(a) * r + s);
        }
        const float a = 1.1f + 1.4f * float(v), b = 2.6f + 1.9f * float(v); // It stopped long ago.
        k.rod(ink, {0, 0, .041f}, {std::cos(a) * .075f, std::sin(a) * .075f, .041f}, .005f, 4);
        k.rod(ink, {0, 0, .044f}, {std::cos(b) * .11f, std::sin(b) * .11f, .044f}, .0035f, 4);
        break;
    }
    case Hung::Mirror: {
        static constexpr glm::vec3 rims[] = {{.42f, .05f, .05f}, {.10f, .28f, .20f}, {.46f, .40f, .28f}, {.10f, .06f, .04f}};
        k.board(ink, {-w + .01f, -h + .01f, 0}, {w - .01f, h - .01f, .006f});
        p.frame(sheet(rims[v]), w, h, .028f, .02f);
        k.b.tint = glm::vec3(1);
        k.b.quad(Surface::Pane, {-w + .028f, -h + .028f, .009f}, {1, 0, 0}, {0, 1, 0}, 2 * w - .056f, 2 * h - .056f);
        break;
    }
    case Hung::Blessing: { // Red paper on its corner, pasted up at New Year.
        const auto lozenge = [&](Stuff s, float r) {
            k.b.tint = s.tint;
            k.b.face(s.surface, {0, -r, p.z}, {r, 0, p.z}, {0, r, p.z}, {-r, 0, p.z}, glm::normalize(glm::vec3(1, 1, 0)));
            p.next();
        };
        const float r = std::min(w, h);
        lozenge(gold, r);
        lozenge(red, r - .022f);
        const Stuff brush = v % 2 ? gold : ink;
        // The sign for luck: an altar at the left; a stroke, a mouth and a field at the right.
        const float s = r * .4f;
        const auto stroke = [&](float x0, float y0, float x1, float y1) { p.flat(brush, x0 * s, y0 * s, x1 * s, y1 * s); };
        stroke(-.62f, .72f, -.42f, .98f), stroke(-.95f, .4f, -.12f, .56f), stroke(-.6f, -1, -.42f, .4f);
        if (!k.level) stroke(-.9f, -.12f, -.6f, .06f), stroke(-.42f, -.05f, -.2f, .12f);
        stroke(.05f, .8f, .98f, .94f);
        stroke(.18f, .3f, .3f, .62f), stroke(.74f, .3f, .86f, .62f), stroke(.18f, .54f, .86f, .64f), stroke(.18f, .28f, .86f, .38f);
        stroke(.06f, -.96f, .19f, .1f), stroke(.85f, -.96f, .98f, .1f), stroke(.06f, 0, .98f, .11f), stroke(.06f, -.96f, .98f, -.85f);
        stroke(.19f, -.49f, .85f, -.37f), stroke(.46f, -.85f, .58f, 0);
        break;
    }
    case Hung::Photographs: { // One large, and small ones round it.
        const Stuff wood = timber(v);
        const auto photo = [&](float x, float y, float size, int hue) {
            const float a = size * .4f + .02f, b = size * .5f + .02f;
            p.z = .012f;
            k.board(wood, {x - a - .012f, y - b - .012f, 0}, {x + a + .012f, y + b + .012f, p.z});
            p.flat(white, x - a, y - b, x + a, y + b);
            p.next();
            portrait(p, x, y, size, hue);
        };
        photo(-.05f, .0f, .42f, v);
        photo(-w + .11f, .14f, .2f, v + 1);
        photo(-w + .11f, -.14f, .2f, v + 2);
        photo(w - .15f, .14f, .24f, v + 3);
        photo(w - .13f, -.17f, .2f, v);
        break;
    }
    case Hung::Poster: {
        static constexpr glm::vec3 inks[] = {{.10f, .22f, .36f}, {.44f, .25f, .06f}, {.32f, .06f, .14f}, {.09f, .26f, .20f}};
        k.board(faded(white, .92f), {-w, -h, 0}, {w, h, p.z}, B::Front);
        p.flat(sheet(inks[v]), -w + .012f, -h + .012f, w - .012f, h - .012f);
        p.next();
        portrait(p, 0, -.02f, .58f, v + 2);
        p.next();
        p.flat(gold, -w + .05f, -h + .06f, w - .05f, -h + .13f);
        lines(p, -w + .06f, w - .12f, h - .05f, .045f, 2, white);
        for (const float x : {-w, w}) k.board(faded(cream, 1.1f), {x - .03f, h - .02f, p.z}, {x + .03f, h + .01f, p.z + .001f}, B::Front); // Tape.
        break;
    }
    case Hung::Notices: {
        k.board(sheet(v % 2 ? glm::vec3(.05f, .15f, .10f) : glm::vec3(.09f, .12f, .24f)), {-w + .02f, -h + .02f, 0}, {w - .02f, h - .02f, .010f});
        p.frame(metal, w, h, .025f, .022f);
        p.z = .0105f;
        p.flat(red, -.32f, h - .115f, .32f, h - .045f);
        det::Rng rng(det::child(0x9071ce, uint64_t(v)));
        for (int i = 0; i < 4; ++i)
            for (int row = 0; row < 2; ++row) {
                const bool gone = rng.chance(1, 5), wide = rng.chance(1, 4), pink = rng.chance(1, 6);
                const float dx = float(rng.range(-20, 20)) * .001f, dy = float(rng.range(-20, 20)) * .001f, shade = .8f + .06f * float(rng.below(4));
                if (gone) continue; // It came off.
                const float x = -w + .2f + .335f * float(i) + dx, y = (row ? -.24f : .1f) + dy, a = wide ? .14f : .105f, b = .145f;
                p.z = .0105f;
                p.flat(pink ? sheet({.46f, .30f, .28f}) : faded(white, shade), x - a, y - b, x + a, y + b);
                p.next();
                p.flat(ink, x - a * .5f, y + b - .04f, x + a * .5f, y + b - .02f);
                lines(p, x - a + .02f, x + a - .02f, y + b - .06f, .022f, 8, faded(white, .38f));
            }
        break;
    }
    case Hung::Banner: { // Of red velvet with gold letters: thanks to whoever works here.
        k.board({Surface::Cloth, red.tint}, {-w, -h + .1f, 0}, {w, h - .02f, p.z});
        for (const float x : {-w + .015f, w - .035f}) p.flat(gold, x, -h + .11f, x + .02f, h - .03f);
        p.flat(gold, -w, -h + .1f, w, -h + .125f);
        for (const float x : {-.1f, .1f})
            for (int i = 0; i < 4; ++i) {
                const float y = h - .16f - .13f * float(i), s = .042f;
                p.flat(gold, x - s, y + s * .35f, x + s, y + s * .75f);
                p.flat(gold, x - s * .2f, y - s, x + s * .2f, y + s);
                if (!k.level) p.flat(gold, x - s * .8f, y - s * .45f, x + s * .8f, y - s * .1f);
            }
        for (int i = 0; i < 14 && !k.level; ++i) { // The fringe.
            const float x = -w + 2 * w * (float(i) + .5f) / 14;
            k.board({Surface::Cloth, gold.tint}, {x - .013f, -h + (i % 2 ? .012f : 0.f), 0}, {x + .013f, -h + .1f, p.z}, B::Front);
        }
        k.rod(gold, {-w - .03f, h - .02f, .012f}, {w + .03f, h - .02f, .012f}, .012f, 8);
        break;
    }
    }
}

// What hangs in a room, likeliest first, and how many of a hundred have it.
struct Habit {
    Hung what;
    uint32_t share;
};
std::span<const Habit> habits(RoomType t, bool home) {
    using enum Hung;
    static constexpr Habit hall[] = {{Blessing, 45}, {Calendar, 50}, {Mirror, 45}, {Picture, 40}, {Clock, 35}, {Photographs, 35}, {Certificates, 30}, {Scroll, 25}, {Picture, 30}, {Poster, 20}};
    static constexpr Habit living[] = {{Picture, 65}, {Clock, 60}, {Calendar, 45}, {Certificates, 40}, {Photographs, 40}, {Scroll, 30}, {Blessing, 25}};
    static constexpr Habit bedroom[] = {{Poster, 40}, {Photographs, 35}, {Calendar, 25}, {Mirror, 25}, {Certificates, 20}, {Picture, 20}};
    static constexpr Habit dining[] = {{Picture, 50}, {Calendar, 45}, {Clock, 35}, {Scroll, 25}, {Blessing, 20}};
    static constexpr Habit shop[] = {{Calendar, 55}, {Clock, 45}, {Poster, 45}, {Poster, 35}, {Banner, 20}};
    static constexpr Habit office[] = {{Notices, 50}, {Clock, 55}, {Banner, 45}, {Calendar, 40}, {Banner, 30}, {Picture, 25}};
    static constexpr Habit meeting[] = {{Banner, 60}, {Picture, 55}, {Banner, 45}, {Clock, 50}, {Certificates, 40}};
    static constexpr Habit shared[] = {{Notices, 70}, {Notices, 45}, {Picture, 35}, {Clock, 30}, {Notices, 30}};
    switch (t) {
    case RoomType::Hall: return home ? std::span<const Habit>(hall) : shared;
    case RoomType::Lobby: return shared;
    case RoomType::Living: return living;
    case RoomType::Bedroom: return bedroom;
    case RoomType::Dining: return dining;
    case RoomType::Shop: return shop;
    case RoomType::Office: return office;
    case RoomType::Meeting: return meeting;
    default: return {};
    }
}

// Bare wall in a room, along the wall's own line.
struct Bare {
    int32_t wall, from, to;
};
std::vector<Bare> bare(const Building& b, const Floor& f, int32_t room) {
    std::vector<Bare> out;
    for (int32_t i = 0; i < int32_t(f.walls.size()); ++i) {
        const Wall& w = f.walls[size_t(i)];
        if (w.removed || w.open || (w.low != room && w.high != room) || w.low == w.high) continue;
        const bool upright = w.vertical();
        const int32_t line = upright ? w.x0 : w.y0, start = upright ? w.y0 : w.x0, side = w.high == room ? 1 : -1;
        std::vector<std::pair<int32_t, int32_t>> taken;
        // Whatever stands within reach before the wall.
        const auto before = [&](const Rect& r, int32_t reach) {
            const int32_t low = upright ? r.x0 : r.y0, high = upright ? r.x1 : r.y1;
            if (side > 0 ? low < line + reach && high > line : high > line - reach && low < line)
                taken.emplace_back((upright ? r.y0 : r.x0) - 100, (upright ? r.y1 : r.x1) + 100);
        };
        for (const Door& d : f.doors)
            if (d.wall == i) taken.emplace_back(start + d.offset - 200, start + d.offset + d.width + 200);
        for (const Window& v : f.windows)
            if (v.wall == i) taken.emplace_back(start + v.offset - 200, start + v.offset + v.width + 200);
        for (const Rect& s : b.shafts) before(s, 300);
        for (const Rect& c : f.columns) before(c, 400);
        for (const Furniture& t : f.furniture)
            if (t.room == room && (spec(t.type).tall || t.type == FurnitureType::TvStand || t.type == FurnitureType::Workstation)) before(t.box, 500);
        std::ranges::sort(taken);
        int32_t at = start + 250;
        const int32_t end = start + w.length() - 250;
        for (const auto& [from, to] : taken) {
            if (std::min(from, end) > at) out.push_back({i, at, std::min(from, end)});
            at = std::max(at, to);
        }
        if (end > at) out.push_back({i, at, end});
    }
    return out;
}
} // namespace

void hangings(Library& library, const Building& b, int32_t storey, std::vector<Instance>& out) {
    const Floor& f = b.floors[size_t(storey)];
    for (int32_t r = 0; r < int32_t(f.rooms.size()); ++r) {
        const Room& room = f.rooms[size_t(r)];
        const auto wanted = habits(room.type, room.household >= 0);
        if (wanted.empty()) continue;
        std::vector<Bare> walls = bare(b, f, r);
        // By its place, so that what changes elsewhere moves nothing here.
        const uint64_t home = room.household < 0 ? b.request.building : b.households[size_t(room.household)].seed;
        det::Rng rng(det::child(det::child(home, uint64_t(0x4a16 + f.level + 64)), room.box.x0, room.box.y0));
        int32_t length = 0;
        for (const Bare& w : walls) length += w.to - w.from;
        int32_t left = std::clamp(length / 2600, 1, 12);
        // A great room has more of everything.
        for (size_t n = 0; n < wanted.size() * size_t(std::clamp(length / 14000, 1, 4)); ++n) {
            const Habit& h = wanted[n % wanted.size()];
            const bool has = rng.below(100) < h.share;
            const int make = int(rng.below(Makes));
            const uint32_t which = rng.below(1u << 16);
            const int32_t where = int32_t(rng.below(701)) + 150; // Of a thousand.
            if (!has || left == 0) continue;
            const Size s = sizeOf(h.what, make);
            if (s.middle + s.height / 2 > f.height - 350) continue;
            std::vector<size_t> fit;
            for (size_t i = 0; i < walls.size(); ++i)
                if (walls[i].to - walls[i].from >= s.width + 100) fit.push_back(i);
            if (fit.empty()) continue;
            const size_t chosen = fit[which % fit.size()];
            const Bare at = walls[chosen];
            const int32_t from = at.from + int32_t(int64_t(at.to - at.from - s.width) * where / 1000), centre = from + s.width / 2;
            walls[chosen].to = from - 250;
            walls.push_back({at.wall, from + s.width + 250, at.to});
            --left;
            const Wall& w = f.walls[size_t(at.wall)];
            const int32_t side = w.high == r ? 1 : -1, face = (w.vertical() ? w.x0 : w.y0) + side * w.thickness / 2;
            Instance i;
            i.shape = cut(library, {HangingPiece, int32_t(h.what), make}, [&](Bench& k) {
                // Frames hang a little crooked by now.
                const float lean = h.what == Hung::Clock || h.what == Hung::Notices || h.what == Hung::Blessing ? 0.f : float(make - 1) * .012f;
                k.b.turn = glm::mat3(std::cos(lean), std::sin(lean), 0, -std::sin(lean), std::cos(lean), 0, 0, 0, 1);
                draw(k, h.what, make, {metres(s.width) * .5f, metres(s.height) * .5f});
                k.b.turn = glm::mat3(1);
            });
            i.floor = storey;
            i.position = {metres(w.vertical() ? face : centre), metres(f.elevation + s.middle), -metres(w.vertical() ? centre : face)};
            i.turn = w.vertical() ? glm::vec2(0, side) : glm::vec2(-side, 0); // +Z out of the wall.
            i.reach = 20;
            i.role = Role::Alone;
            out.push_back(i);
        }
    }
}

} // namespace be::building::kit
