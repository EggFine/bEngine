#include "Audio/Impact.hpp"
#include "Audio/Synthesis.hpp"

#include <array>

namespace be::audio {
using namespace synthesis;
namespace {
constexpr float Highest = 15000;

struct Mode {
    float hz, decay, level; // Seconds to 1/e, pascals at one metre.
};
// Many tiny sounds: cracks of grit, rolling stones, leaves, spray.
struct Grains {
    int count = 0;
    float tone = 4000, level = 0, start = 0, length = .05f, body = .0012f;
    float rise = 0; // Where in the length they are densest, 0 to 1.
};
struct Bubbles {
    int count = 0;
    float low = 500, high = 4000, level = 0, start = 0, length = .2f;
};
// A push of air or a slap: noise between two pitches with its own swell.
struct Hiss {
    float low = 300, high = 3000, level = 0, start = 0, attack = .001f, decay = .01f;
};
struct Ring {
    float start = 0;
    std::vector<Mode> modes;
};
struct Plan {
    std::vector<Ring> rings;
    std::vector<Grains> grains;
    std::vector<Bubbles> bubbles;
    std::vector<Hiss> hiss;
};

float speedIn(const Material& m) { return std::sqrt(m.stiffness * 1e9f / m.density); }

// How long the two touch, after Hertz: heavy and soft is long, hard is short.
float touch(const Impact& i) {
    const float e = 1e9f / (1 / i.striker.material->stiffness + 1 / i.struck.material->stiffness);
    const float round = std::clamp(i.striker.size * .15f, .003f, .08f);
    const float t = 2.87f * std::pow(i.mass * i.mass / (e * e * round * std::max(i.speed, .05f)), .2f);
    return std::clamp(t, .00006f, .03f);
}

// The notes of one piece when `impulse` is given to it over `contact` seconds.
void excite(const Piece& p, float impulse, float speed, float contact, float wet, Random& where, Ring& out) {
    const Material& m = *p.material;
    if (m.fluid > .5f) return;
    const float h = p.thickness > 0 ? p.thickness : m.thickness, size = std::max(p.size, .01f), c = speedIn(m);
    Random shape(p.body * 977 + uint32_t(p.form) + 3);
    std::array<float, 48> hz{};
    int count = 0;
    float weight = 0, area = 0, minor = size;
    if (p.form == Form::Bar) {
        // Bending of a free bar. Short waves in a thick bar travel slower.
        constexpr std::array<float, 10> root{4.730f, 7.853f, 10.996f, 14.137f, 17.279f, 20.420f, 23.562f, 26.704f, 29.845f, 32.987f};
        const float radius = h * .5f, turn = radius * .7f;
        for (const float r : root) {
            const float f = r * r / (2 * Pi * size * size) * c * turn / std::sqrt(1 + 4.2f * std::pow(r * turn / size, 2.f));
            hz[size_t(count++)] = f;
            hz[size_t(count++)] = f * shape.between(1.001f, 1.006f); // Across, never quite the same.
        }
        weight = m.density * size * h * h * .25f;
        area = size * h * 2;
        minor = h;
    } else if (p.form == Form::Plate) {
        const float narrow = shape.between(.4f, .95f), base = .4534f * c * h / (size * size);
        const float first = base * (1 + 1 / (narrow * narrow));
        if (first * 40 > Highest) {
            for (int a = 1; a <= 9; ++a)
                for (int b = 1; b <= 9 && count < 48; ++b)
                    if (const float f = base * (float(a * a) + float(b * b) / (narrow * narrow)); f < Highest)
                        hz[size_t(count++)] = f * shape.between(.985f, 1.015f);
        } else {
            // A large thin sheet has thousands of notes. Hearing cannot tell a
            // spread of forty-eight from all of them.
            const float low = std::max(first, 45.f), step = std::pow(Highest * .8f / low, 1 / 47.f);
            for (float f = low; count < 48; f *= step) hz[size_t(count++)] = f * shape.between(.94f, 1.06f);
        }
        weight = m.density * h * size * size * narrow;
        area = size * size * narrow;
    } else {
        const float base = .42f * c / size;
        for (const float r : {1.f, 1.36f, 1.71f, 2.23f, 2.64f, 3.12f, 3.77f, 4.4f})
            if (count < 48) hz[size_t(count++)] = base * r * shape.between(.94f, 1.06f);
        weight = m.density * size * size * std::min(size, h * 3);
        area = size * size;
    }
    // Metres per second. Never faster than what struck it, and most of a blow
    // moves the piece as a whole or stays where it landed.
    const float moved = .05f * std::min(impulse / std::max(weight * .25f, .002f), 2 * speed);
    const float critical = 343 * 343 / (1.8f * c * h), across = 343 / (Pi * minor);
    const float loss = m.loss + .22f * p.held + .02f * wet;
    for (int i = 0; i < count; ++i) {
        const float f = hz[size_t(i)];
        if (f < 25 || f > Highest) continue;
        const float reach = f * contact * 1.3f, pushed = 1 / (1 + reach * reach);
        // Small things and thin sheets hardly move the air at low notes.
        const float shed = std::min(1.f, f / across) *
                           (p.form == Form::Plate && f < critical ? .1f + .9f * std::pow(f / critical, 2.f) : 1.f);
        const float spot = std::abs(std::sin(where.between(.08f, 1.5f) * std::sqrt(float(i) + 1.6f) * 2));
        const float level = 415 * moved * std::sqrt(area / (2 * Pi)) * pushed * shed * spot / std::sqrt(float(count));
        out.modes.push_back({f, std::clamp(1 / (Pi * f * loss), .0007f, 2.4f), level});
    }
}

float pascals(float db) { return 2e-5f * std::pow(10.f, db / 20); }

// What the surface itself does: grit cracks, loose parts roll, water splashes.
void surface(Plan& plan, const Material& m, float energy, float wet, float start) {
    const float strength = 10 * std::log10(std::max(energy, 1e-4f));
    if (m.grit > 0 && m.loose < .5f)
        plan.grains.push_back({int(m.grit * (24 + 16 * std::sqrt(energy)) * (1 - .6f * wet)) + 1, m.gritTone,
                               pascals(50 + strength * .7f + 8 * m.grit), start, .035f + m.settle, .0011f, 0});
    if (m.loose > 0)
        plan.grains.push_back({int(m.loose * std::clamp(70 + 60 * energy, 20.f, 500.f)), m.gritTone,
                               pascals(54 + strength * .8f + 6 * m.loose), start, m.settle * 2.4f, .0018f, .25f});
    if (const float splash = m.fluid; splash > 0) {
        // A slap, then what it threw up comes down. Few bubbles: they sing,
        // and only a stone dropped into deep water does that.
        // Mud does the same, thicker, lower and with less flying about.
        const float thin = std::min(1.f, m.gritTone / 2500), flies = splash * thin * thin;
        plan.hiss.push_back({260 * thin, 5200 * thin, pascals(60 + strength * .8f) * splash, start, .0008f / thin, .012f / thin});
        plan.hiss.push_back({1800 * thin, 9000 * thin, pascals(50 + strength) * flies, start + .004f, .010f, .05f});
        plan.grains.push_back({int(flies * std::clamp(60 + 60 * energy, 30.f, 260.f)), 5200 * thin,
                               pascals(52 + strength * .8f) * flies, start + .02f, .22f, .0005f / thin, .2f});
        plan.bubbles.push_back({int(splash * 14), 420, 1900, pascals(47 + strength * .8f) * splash, start + .02f, .2f});
    }
}

Plan plan(const Impact& i) {
    Plan p;
    Random where(i.seed);
    const float contact = touch(i) * where.between(.85f, 1.2f), impulse = i.mass * i.speed * 1.4f;
    Ring ring;
    // Each takes the blow with the lighter of the two behind it.
    excite(i.struck, impulse, i.speed, contact, i.wet, where, ring);
    excite(i.striker, impulse, i.speed, contact, i.wet, where, ring);
    p.rings.push_back(std::move(ring));
    const float energy = .5f * i.mass * i.speed * i.speed;
    for (const auto* m : {i.striker.material, i.struck.material}) surface(p, *m, energy, i.wet, 0);
    if (i.wet > .5f) surface(p, materials::Water, energy * .5f * i.wet, 0, .002f);
    // The air pushed aside and the first bite of the contact.
    const float strength = 10 * std::log10(std::max(energy, 1e-4f)), top = std::clamp(.55f / contact, 160.f, 9000.f);
    p.hiss.push_back({top * .15f, top, pascals(58 + strength * .8f), 0, contact * .3f, contact + .003f});
    // A solid lump stopped dead shoves the air aside all at once. That is most of
    // a hammer on a wall: its own notes lie above hearing. What is soft takes long.
    if (i.striker.form == Form::Lump) {
        const float volume = i.mass / i.striker.material->density;
        p.hiss.push_back({top * .3f, top * 2, 1.2f * volume * i.speed / (4 * Pi * 343 * contact * contact), 0, contact * .3f, contact + .0012f});
    }
    if (i.slide > 0) {
        const float rough = std::max(i.striker.material->grit, i.struck.material->grit);
        p.hiss.push_back({900, 2500 + 5000 * rough, pascals(46 + 20 * std::log10(1 + i.slide) + 14 * rough), 0, .03f,
                          std::clamp(.12f / (i.slide + .3f), .03f, .3f)});
    }
    return p;
}

// Water under a shoe, by its depth in metres. A film only clings to the sole.
// Up to the welt the sole slaps it flat and throws drops about. Above that the
// foot wades: it pushes water aside, and drags some along on the way out.
void puddle(Plan& plan, float depth, float force, float strength, float rolls, Random& r) {
    if (depth <= 0) return;
    const float film = std::min(depth / .0006f, 1.f), pool = std::clamp((depth - .001f) / .012f, 0.f, 1.f);
    const float wade = std::clamp((depth - .025f) / .06f, 0.f, 1.f), slap = pool * (1 - .75f * wade);
    const auto level = [&](float db) { return pascals(db + strength); };
    // The film lets go of the sole with a short, dull rip.
    plan.hiss.push_back({900, 4200, level(37) * film, rolls + .055f, .012f, .016f});
    plan.grains.push_back({int(26 * film), 3600, level(38) * film, rolls + .05f, .07f, .0005f, .3f});
    if (pool > 0) {
        // Heel, then the flat of the foot, which is larger and slower.
        const float gap = rolls * r.between(.55f, .75f);
        plan.hiss.push_back({380, 7500, level(57) * slap, .001f, .0004f, r.between(.005f, .008f)});
        plan.hiss.push_back({240, 5200, level(59) * slap, gap, .0012f, r.between(.010f, .016f)});
        plan.hiss.push_back({1500, 8500, level(49) * slap, gap + .004f, .010f, .034f});
        // Drops thrown out low over the ground, down again within a quarter second.
        const int thrown = int((50 + 130 * force) * pool * (1 - .5f * wade));
        plan.grains.push_back({thrown, 5600, level(52) * pool, gap + .03f, .20f, .0004f, .22f});
        plan.grains.push_back({thrown / 3, 2600, level(50) * pool, gap + .05f, .24f, .0009f, .3f});
        // The sole leaves, and the water it held runs off.
        const float leaves = rolls + r.between(.16f, .21f);
        plan.hiss.push_back({500, 3400, level(46) * pool, leaves, .022f, .030f});
        plan.grains.push_back({int(22 * pool), 3400, level(47) * pool, leaves + .03f, .16f, .0008f, .15f});
    }
    if (wade > 0) {
        // Lumps of water, not a stream: each push breaks into many small ones.
        const float out = rolls + r.between(.20f, .26f);
        plan.hiss.push_back({130, 1100, level(54) * wade, .004f, .016f, .040f});
        plan.grains.push_back({70, 620, level(58) * wade, .008f, .13f, .0060f, .30f});
        plan.grains.push_back({90, 1300, level(55) * wade, rolls * .8f, .17f, .0032f, .35f});
        plan.hiss.push_back({500, 4200, level(45) * wade, rolls + .03f, .035f, .055f});
        plan.grains.push_back({60, 850, level(54) * wade, out, .14f, .0048f, .40f});
        plan.grains.push_back({40, 3000, level(49) * wade, out + .06f, .20f, .0010f, .25f});
        plan.bubbles.push_back({int(9 * wade), 260, 1100, level(43) * wade, rolls + .03f, .25f});
    }
}

Plan plan(const Footstep& s) {
    Plan p;
    const Material& g = *s.ground;
    Random r(s.seed);
    const float force = std::clamp(s.force, .02f, 1.2f) * r.between(.86f, 1.12f);
    // From 0 for turf to 1 for stone.
    const float hard = std::clamp((std::log10(g.stiffness) + 2) / 3.2f, 0.f, 1.f) * (1 - g.fluid);
    const float wet = std::max(s.wet, s.depth > .001f ? 1.f : 0.f);
    // Water up to the ankle takes the bite out of the ground below it.
    const float felt = 1 / (1 + 14 * s.depth);
    const float strength = 26 * std::log10(force / .45f), rolls = r.between(.10f, .14f) * (1.25f - .5f * force);
    const float energy = s.weight / 65 * 2.2f * force * force / (.45f * .45f);
    const float heel = pascals(54 + strength) * felt, low = r.between(84, 98) * (.72f + .3f * hard);
    const float slack = .024f - .006f * hard;
    Ring ring;
    for (const auto& [ratio, level] : {std::pair{1.f, 1.f}, {1.62f, .6f}, {2.4f, .4f}, {3.9f, .2f}})
        ring.modes.push_back({low * ratio * r.between(.96f, 1.04f), slack / ratio, heel * level * r.between(.7f, 1)});
    const float sole = std::clamp(std::log10(s.sole->stiffness * 50 + 1) / 3, 0.f, 1.f); // Leather and steel tips click.
    p.hiss.push_back({350, 1500 + 1700 * hard + 3000 * sole, pascals(43 + 9 * hard + 8 * sole + strength) * felt, 0, .0006f, .007f});
    p.hiss.push_back({500, 1800 + 2200 * hard, pascals(40 + 9 * hard + strength) * felt, rolls, .002f, .012f});
    if (s.hollow > 0) {
        // Boards on joists, struck by the heel and again by the ball of the foot.
        const Piece board{&g, Form::Plate, .85f, g.thickness, .25f + .3f * (1 - s.hollow), 1 + s.seed % 5};
        const float push = s.weight * .02f * force * s.hollow;
        excite(board, push, 12 * force, .0035f, wet, r, ring);
        ring.modes.push_back({r.between(88, 118), .034f, heel * 1.1f * s.hollow});
        Ring second{rolls, {}};
        excite(board, push * .35f, 5 * force, .007f, wet, r, second);
        p.rings.push_back(std::move(second));
    }
    p.rings.push_back(std::move(ring));
    surface(p, g, energy, wet, 0);
    if (g.grit > 0) // The ball of the foot turns on the same grit.
        p.grains.push_back({int(g.grit * 60), g.gritTone, pascals(46 + strength + 8 * g.grit), rolls * .6f, .13f, .0012f, .5f});
    puddle(p, std::max(s.depth, .0006f * s.wet), force, strength, rolls, r);
    const float drag = s.scuff + .12f * r.unit();
    p.hiss.push_back({1300, 5200, pascals(38 + 20 * drag + 6 * g.grit + strength * .5f), rolls + .02f, .03f, .035f + .08f * s.scuff});
    if (g.loose > .5f) p.hiss.push_back({1300, 5200, pascals(45 + strength * .6f), 0, .06f, .075f}); // Blades brushed aside.
    return p;
}

// Peak pressure, taking the parts as unrelated.
float strongest(const Plan& p) {
    float sum = 0;
    for (const auto& ring : p.rings)
        for (const auto& m : ring.modes) sum += m.level * m.level;
    for (const auto& g : p.grains) sum += g.level * g.level;
    for (const auto& b : p.bubbles) sum += b.level * b.level;
    for (const auto& h : p.hiss) sum += h.level * h.level;
    return std::sqrt(sum);
}
float decibels(const Plan& p) { return 20 * std::log10(std::max(strongest(p), 2e-5f) / 2e-5f); }

// From here on a plan becomes samples.

void sing(Track& out, const Ring& ring) {
    const auto first = size_t(ring.start * Rate);
    for (const auto& m : ring.modes) {
        if (m.level < 2e-6f || first >= out.size()) continue;
        // A decaying sine, each sample from the two before it.
        const double turn = 2 * std::numbers::pi * double(m.hz) / Rate, keep = std::exp(-1 / (double(m.decay) * Rate));
        const double a = 2 * keep * std::cos(turn), b = keep * keep;
        double before = 0, now = double(m.level) * keep * std::sin(turn);
        const size_t end = std::min(out.size(), first + size_t(m.decay * 8 * Rate) + 2);
        for (size_t n = first + 1; n < end; ++n) {
            out[n] += float(now);
            const double after = a * now - b * before;
            before = now;
            now = after;
        }
    }
}

void crackle(Track& out, const Grains& g, Random& r) {
    std::array<Track, 9> kinds;
    for (auto& k : kinds) {
        const float tone = g.tone * std::exp(r.between(-.75f, .7f));
        k = breath(r, tone * .6f, std::min(tone * 1.7f, 18000.f), .0001f, g.body * r.between(.5f, 2), 1);
    }
    for (int i = 0; i < g.count; ++i) {
        // Dense near `rise`, thinning out afterwards.
        const float u = g.rise > 0 ? std::abs(g.rise + r.bell() * .22f) : -std::log(1 - .98f * r.unit()) / 4;
        // Many small ones and a few large, the largest of which reach `level`.
        lay(out, kinds[r.next() % kinds.size()], g.start + u * g.length, g.level * std::exp(.8f * r.bell() - 1.7f));
    }
}

void bubble(Track& out, const Bubbles& b, Random& r) {
    for (int i = 0; i < b.count; ++i) {
        const float hz = b.low * std::pow(b.high / b.low, r.unit()), start = b.start - std::log(1 - .95f * r.unit()) / 3 * b.length;
        const float level = b.level * std::exp(.7f * r.bell() - 1.4f) * std::sqrt(b.low / hz);
        // The pitch climbs as the bubble nears the surface. Rotating a vector
        // by a slowly growing angle avoids a sine per sample.
        const float turn = 2 * Pi * hz / Rate, climb = turn * 2 * r.between(.5f, 4) / Rate;
        float x = 1, y = 0, cx = std::cos(turn), cy = std::sin(turn), grown = 1, faded = level;
        const float gx = std::cos(climb), gy = std::sin(climb), swell = std::exp(-hz / Rate), fade = std::exp(-hz / 6 / Rate);
        const auto first = size_t(start * Rate), length = size_t(Rate * 34 / hz);
        for (size_t n = first; n < std::min(out.size(), first + length); ++n) {
            grown *= swell, faded *= fade;
            out[n] += y * faded * (1 - grown);
            const float nx = x * cx - y * cy, ny = x * cy + y * cx, ncx = cx * gx - cy * gy, ncy = cx * gy + cy * gx;
            x = nx, y = ny, cx = ncx, cy = ncy;
        }
    }
}

Clip samples(const Plan& p, uint32_t seed) {
    // Long enough for everything that is still above a thousandth of the peak.
    const float floor = strongest(p) * .001f;
    float length = .05f;
    for (const auto& ring : p.rings)
        for (const auto& m : ring.modes)
            if (m.level > floor) length = std::max(length, ring.start + m.decay * std::log(m.level / floor));
    for (const auto& h : p.hiss) length = std::max(length, h.start + 3 * h.attack + 6 * h.decay);
    for (const auto& g : p.grains) length = std::max(length, g.start + g.length * 1.1f);
    for (const auto& b : p.bubbles) length = std::max(length, b.start + b.length * 1.1f);
    Track out(size_t(std::min(length, 4.f) * Rate));
    Random r(seed ^ 0x51ED27u);
    for (const auto& ring : p.rings) sing(out, ring);
    for (const auto& h : p.hiss) lay(out, breath(r, h.low, h.high, h.attack, h.decay, h.level), h.start);
    for (const auto& g : p.grains) crackle(out, g, r);
    for (const auto& b : p.bubbles) bubble(out, b, r);
    return finish(out);
}
} // namespace

float loudness(const Impact& i) { return decibels(plan(i)); }
float loudness(const Footstep& s) { return decibels(plan(s)); }
Clip render(const Impact& i) { return samples(plan(i), i.seed); }
Clip render(const Footstep& s) { return samples(plan(s), s.seed); }

float loudness(const Swing& s) {
    // A rod of a centimetre by half a metre at 12 m/s, and the sixth power of the speed for the energy.
    return 46 + 60 * std::log10(std::max(s.speed, .1f) / 12) + 10 * std::log10(std::max(s.length * s.width, 1e-5f) / .005f);
}
Clip render(const Swing& s) {
    Random r(s.seed);
    const float time = std::clamp(s.time, .05f, 2.f), late = r.between(.52f, .64f);
    Track out(size_t(time * Rate));
    float a = 0, b = 0, c = 0, d = 0, up = 0, down = 0;
    for (size_t i = 0; i < out.size(); ++i) {
        // Gathers speed, is fastest past the middle, and is stopped sooner than it began.
        const float t = float(i) / float(out.size());
        const float share = std::pow(std::sin(.5f * Pi * (t < late ? t / late : (1 - t) / (1 - late))), 1.5f);
        if (i % 32 == 0) {
            const float hz = std::clamp(.2f * s.speed * share / std::max(s.width, .001f), 20.f, 4000.f);
            up = opening(hz * 7), down = opening(hz * .8f);
        }
        a += up * (r.noise() - a);
        b += up * (a - b);
        c += down * (b - c);
        d += down * (b - c - d);
        // Less of the noise gets through a narrow filter, whatever the wake does.
        out[i] = (b - c - d) / std::sqrt(up) * share * share * share;
    }
    return finish(out);
}

} // namespace be::audio
