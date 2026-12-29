#include "Core/Features.hpp"
#include "UI/Guide.hpp"
#include "Platform/SharedPads.hpp"
#include <iostream>
#include <source_location>
#include <stdexcept>
#include <string>

namespace {
void check(bool ok, std::source_location where = std::source_location::current()) {
    if (!ok) throw std::runtime_error("Guidance test failed on line " + std::to_string(where.line()));
}
} // namespace
int main() try {
    constexpr be::Features<5> options{{2, 4, 0, 16, 8}};
    static_assert(options.include(1) == 7 && options.include(8) == 24);
    static_assert(options.exclude(31, 4) == 24 && options.exclude(31, 8) == 7);
    static_assert(!options.valid(32) && !options.valid(3) && options.valid(31));
    using namespace be::ui;
    Controls<int> c;
    c.steer(1, 0);
    check(!c.focus());
    c.add(0, 0, 90, 50, 1);
    c.add(110, 0, 90, 50, 2);
    c.add(2, 60, 90, 50, 3);
    check(!c.select(0) && c.select(1));
    c.steer(1, 0);
    check(c.focus() == 2 && c.bounds(2)->x == 110);
    c.steer(-1, 0);
    c.steer(0, 1);
    check(c.focus() == 3);
    c.begin();
    c.add(0, 0, 1, 1, 4);
    c.steer(0, 1);
    check(c.focus() == 4);
    check(flow({0, 0, 500, 400}, 6, 150, 10, 4).columns == 3);
    check(flow({0, 0, 130, 400}, 6, 150, 10, 4).rows == 6);
    check(fontSize(20, 1.25f, 23) == 23 && fontSize(20, 1, 30) == 20);
    float area = 0;
    for (auto r : spotlight({0, 0, 100, 50}, {-10, 0, 30, 20})) area += r.w * r.h;
    check(area == 4600);
    Guide g;
    const GuideStep path[]{{2, 2}, {3, 0}};
    g.start(path);
    check(!g.advance(1) && g.fraction() == .5f);
    g.pause(true);
    check(!g.advance(4));
    g.pause(false);
    check(g.advance(4) && !g.accept(7) && g.accept(2));
    check(!g.advance(30) && g.accept(3) && g.done() && !g.accept(-1));
    be::PadTurn pads;
    check(!pads.claim(0) && pads.claim(3) && !pads.claim(2));
    pads.lost(2);
    check(!pads.claim(2));
    pads.lost(3);
    check(pads.claim(2));
    pads.release();
    check(pads.claim(3));
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
