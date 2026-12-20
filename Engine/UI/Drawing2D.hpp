#pragma once

#include "Renderer/Renderer2D.hpp"

namespace be::ui {

// Text positions use the visual center of the em, rather than the top edge.
struct Drawing2D {
    Renderer2D& renderer;

    void centered(std::string_view text, float x, float y, TextStyle style) const {
        renderer.text(text, {x - renderer.measure(text,style).x * .5f, y - .54f * style.size}, style);
    }
    void alignedRight(std::string_view text, float x, float y, TextStyle style) const {
        renderer.text(text, {x - renderer.measure(text,style).x, y - .54f * style.size}, style);
    }
    void plane(float x, float y, float radius, Color2D c) const {
        auto p = [=](float a, float b) { return Point2D{x + a*radius, y + b*radius}; };
        renderer.triangle(p(-1,-.19f),p(-.32f,.08f),p(1,-.62f),c);
        renderer.triangle(p(-.23f,.24f),p(.28f,.59f),p(1,-.62f),c);
        c.a = uint8_t(c.a * .68f);
        renderer.triangle(p(-.24f,.24f),p(-.25f,.70f),p(0,.39f),c);
    }
};

} // namespace be::ui
