#include "Audio/Weather.hpp"
#include "Audio/Synthesis.hpp"

namespace be::audio {
using namespace synthesis;

Weather::Weather(uint32_t seed) : random_(Random(seed).next() | 1) {
    set({});
}

float Weather::unit() noexcept {
    random_ ^= random_ << 13, random_ ^= random_ >> 17, random_ ^= random_ << 5;
    return float(random_ >> 8) / float(1 << 24);
}
float Weather::bell() noexcept { return (unit() + unit() + unit() - 1.5f) * 1.96f; }

void Weather::set(const Sky& s) {
    const float rain = std::clamp(s.rain, 0.f, 1.f), wind = std::clamp(s.wind, 0.f, 45.f);
    const float cover = std::clamp(s.cover, 0.f, 1.f), open = std::clamp(s.open, 0.f, 1.f);
    // A quarter of the directions open is already as loud as a field. Below
    // that the sound comes through what gaps there are, and through the walls.
    const float reach = std::sqrt(std::min(1.f, open * 4)), through = .05f + .95f * reach;
    const auto put = [this](Value v, float x) { want_[v].store(x, std::memory_order_relaxed); };
    const float amount = std::pow(rain, .75f);
    put(Bed, .085f * amount * through);
    // Heavier rain has larger drops and a deeper voice. Walls keep the top out.
    put(BedTop, opening((7600 - 1800 * rain) * (.09f + .91f * reach * reach)));
    put(BedLow, opening((900 - 560 * rain) * (.25f + .75f * reach)));
    // The drops one can tell apart fall within a few metres, in the open.
    put(Near, (30 + 420 * rain) * (rain > .004f ? 1 : rain / .004f) * (1 - cover) * std::min(1.f, open * 5));
    const float hard = std::clamp(s.hard, 0.f, 1.f), water = std::clamp(s.water, 0.f, 1.f - hard);
    put(NearTone, 1500 + 3700 * hard + 1300 * water);
    put(NearDecay, .0016f - .0009f * hard);
    put(Wet, .05f + .5f * water + .12f * rain * hard);
    // Overhead: something thin and stiff sings under every drop, a slab only thuds.
    const Material& m = *s.roof;
    const float mass = std::max(m.density * m.thickness, .5f), speed = std::sqrt(m.stiffness * 1e9f / m.density);
    const float critical = 343 * 343 / (1.8f * speed * m.thickness);
    const bool loose = m.loose > .5f;
    const float tone = loose ? m.gritTone * .7f : std::clamp(160 * std::pow(critical / 125, .45f), 160.f, 2600.f);
    put(RoofTone, tone);
    put(RoofDecay, loose ? .0014f : std::clamp(1 / (Pi * tone * (m.loss + .008f)), .0012f, .022f));
    put(RoofLevel, std::min(.36f, 1.1f / std::pow(mass, .75f)) / (1 + .22f * std::max(0.f, s.roofHeight - 2)));
    put(Roof, (20 + 330 * rain) * (rain > .004f ? 1 : rain / .004f) * cover);
    put(Drip, rain > .01f ? cover * std::min(1.f, open * 8) * (.5f + 4 * rain) : 0.f);

    const float force = wind / 10;
    put(Low, .05f * std::pow(force, 1.1f) * (.14f + .86f * reach));
    put(LowTop, opening((110 + 20 * wind) * (.4f + .6f * reach)));
    put(Middle, .016f * force * force * reach);
    put(Leaves, .05f * std::pow(wind / 8, 1.5f) * std::clamp(s.leaves, 0.f, 1.f) * (.06f + .94f * reach));
    // Air pressed through a small gap finds a pitch, though never a clean one.
    const float gap = std::clamp(1 - std::abs(open - .07f) / .07f, 0.f, 1.f);
    put(Draft, .02f * gap * std::clamp((wind - 4) / 10, 0.f, 1.5f));
    put(Side, std::clamp(s.side, -1.f, 1.f) * (1 - .7f * reach));
}

void Weather::wander(Walk& w, float seconds, float pace) noexcept {
    if ((w.left -= seconds) <= 0) {
        w.left = pace * (.4f + 1.4f * unit());
        w.goal = bell();
    }
    // Twice eased, so that the gust itself has no corners.
    const float k = 1 - std::exp(-seconds / (pace * .28f));
    w.slow += (w.goal - w.slow) * k;
    w.at += (w.slow - w.at) * k;
}

void Weather::fall(float hz, float decay, float level, float side) noexcept {
    Drop& d = drops_[size_t(next_)];
    next_ = (next_ + 1) % Drops;
    const float turn = 2 * Pi * std::clamp(hz, 90.f, 14000.f) / Rate, keep = std::exp(-1 / (decay * Rate));
    d.a = 2 * keep * std::cos(turn), d.b = -keep * keep;
    d.y1 = d.y2 = 0;
    d.push = unit() < .5f ? -level * std::sin(turn) : level * std::sin(turn);
    d.pushes = 3;
    d.life = int(decay * 6 * Rate) + 3;
    d.left = std::sqrt(std::max(0.f, .5f - .42f * side));
    d.right = std::sqrt(std::max(0.f, .5f + .42f * side));
}

void Weather::render(float* left, float* right, int frames) noexcept {
    const float seconds = float(frames) / Rate, ease = 1 - std::exp(-seconds / .3f);
    std::array<float, Values> step;
    for (size_t v = 0; v < size_t(Values); ++v) {
        const float to = want_[v].load(std::memory_order_relaxed);
        if (fresh_) now_[v] = to;
        const float after = now_[v] + (to - now_[v]) * ease;
        step[v] = after;
    }
    fresh_ = false;
    std::fill_n(left, frames, 0.f);
    std::fill_n(right, frames, 0.f);

    // How strong the gust is now, on the whole and on each side.
    wander(walks_[0], seconds, 5.5f);
    wander(walks_[1], seconds, 1.7f);
    wander(walks_[2], seconds, 1.9f);
    wander(walks_[3], seconds, 2.6f);
    const float whole = .55f * walks_[0].at;
    const std::array<float, 2> gust{std::exp(whole + .32f * walks_[1].at), std::exp(whole + .32f * walks_[2].at)};
    const float shower = std::exp(.10f * walks_[3].at + .06f * whole * now_[Low] * 20); // Rain comes in waves too.

    const float raining = step[Bed] + step[Near] + step[Roof];
    if (raining > 0) {
        const auto count = [&](float perSecond) {
            // Rare enough per block to roll for each one.
            const float mean = perSecond * shower * seconds;
            int n = int(mean);
            return n + (unit() < mean - float(n) ? 1 : 0);
        };
        const auto size = [&] { return std::min(std::exp(.85f * bell() - .36f), 3.6f); };
        for (int n = count(step[Near]); n > 0; --n) {
            const float side = 2 * unit() - 1;
            fall(step[NearTone] * std::exp(.55f * bell()), step[NearDecay] * (.6f + .9f * unit()), .085f * size(), side);
            // Now and then one lands in standing water.
            if (unit() < step[Wet]) fall(1300 + 3200 * unit(), .0035f + .003f * unit(), .012f * size(), side);
        }
        for (int n = count(step[Roof]); n > 0; --n) {
            const float side = 1.4f * unit() - .7f, level = step[RoofLevel] * size(), tone = step[RoofTone];
            fall(tone * std::exp(.75f * bell()), step[RoofDecay] * (.5f + unit()), .30f * level, side);
            fall(std::min(tone * 3.1f, 7000.f) * std::exp(.3f * bell()), .0008f, .22f * level, side);
        }
        for (int n = count(step[Drip]); n > 0; --n) {
            const float side = std::clamp(step[Side] * 1.5f + .8f * (unit() - .5f), -1.f, 1.f);
            fall(700 + 1500 * unit(), .0016f + .002f * unit(), .10f * size(), side);
        }
    }
    for (Drop& d : drops_) {
        if (d.life <= 0) continue;
        // The drop lands somewhere within the block, not on its edge.
        int n = 0;
        if (d.pushes == 3) n = int(unit() * float(frames - 1));
        for (; n < frames; ++n) {
            const float x = d.pushes > 0 ? (--d.pushes, d.push * (2 * unit() - .6f)) : 0.f;
            const float y = d.a * d.y1 + d.b * d.y2 + x;
            d.y2 = d.y1, d.y1 = y;
            left[n] += d.left * y;
            right[n] += d.right * y;
        }
        d.life -= frames;
    }

    const std::array<float*, 2> out{left, right};
    const bool windy = step[Low] + step[Middle] + step[Leaves] + now_[Low] + now_[Middle] + now_[Leaves] > 1e-6f;
    const bool wet = step[Bed] + now_[Bed] > 1e-6f;
    const float airTop = opening(900), airLow = opening(260), leafTop = opening(6200), leafLow = opening(1700);
    for (size_t e = 0; e < 2; ++e) {
        Channel& c = channel_[e];
        const float share = 1 + (e ? .8f : -.8f) * step[Side];
        const auto level = [&](Value v, float extra) {
            return std::array{now_[v] * extra * share, (step[v] - now_[v]) * extra * share / float(frames)};
        };
        const auto bed = level(Bed, 3.1f * shower), low = level(Low, 9.f * gust[e]), air = level(Middle, 4.2f * gust[e]);
        const auto leaf = level(Leaves, 2.4f * gust[e] * gust[e]);
        const float top = step[BedTop], bottom = step[BedLow], deep = step[LowTop], floor = opening(35);
        uint32_t r = random_ ^ (e ? 0x9E3779B9u : 0u);
        const auto noise = [&r] {
            r ^= r << 13, r ^= r >> 17, r ^= r << 5;
            return float(int32_t(r)) * (1.f / 2147483648.f);
        };
        for (int n = 0; n < frames; ++n) {
            float sum = 0;
            const float x = noise(), at = float(n);
            if (wet) {
                c.a += top * (x - c.a);
                c.b += top * (c.a - c.b);
                c.c += bottom * (c.b - c.c);
                sum += (bed[0] + bed[1] * at) * (c.b - c.c);
            }
            if (windy) {
                const float w = noise();
                c.e += deep * (w - c.e);
                c.f += deep * (c.e - c.f);
                c.g += floor * (c.f - c.g);
                sum += (low[0] + low[1] * at) * (c.f - c.g);
                c.h += airTop * (w - c.h);
                c.i += airLow * (c.h - c.i);
                sum += (air[0] + air[1] * at) * (c.h - c.i);
                c.j += leafTop * (x - c.j);
                c.k += leafTop * (c.j - c.k);
                c.l += leafLow * (c.k - c.l);
                sum += (leaf[0] + leaf[1] * at) * (c.k - c.l);
            }
            out[e][n] += sum;
        }
        if (e == 0) random_ = r ? r : 1;
    }
    if (step[Draft] + now_[Draft] > 1e-6f) {
        // A wide resonance that the gusts push up and down.
        const float hz = 300 * std::exp(.28f * walks_[0].at + .16f * walks_[1].at + .1f * step[Draft] * 50);
        const float keep = std::exp(-Pi * hz * .17f / Rate), a = 2 * keep * std::cos(2 * Pi * hz / Rate), b = -keep * keep;
        const float push = 1 - keep, l = .5f - .4f * step[Side], rr = .5f + .4f * step[Side];
        const float g0 = now_[Draft] * gust[0] * 1.2f, g1 = (step[Draft] - now_[Draft]) * gust[0] * 1.2f / float(frames);
        for (int n = 0; n < frames; ++n) {
            const float y = a * draft1_ + b * draft2_ + push * (2 * unit() - 1);
            draft2_ = draft1_, draft1_ = y;
            const float v = (g0 + g1 * float(n)) * y;
            left[n] += l * v;
            right[n] += rr * v;
        }
    }
    now_ = step;
}

} // namespace be::audio
