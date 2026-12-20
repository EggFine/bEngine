#pragma once

#include "Renderer/Renderer.hpp"
#include <algorithm>
#include <cmath>
#include <string>

struct GraphicsHud {
    bool ray{}, generation{}, motion{};
    be::DlssMode scaling = be::DlssMode::Native;
    float hour = 15.f;
};

// The P1 and P3 atlases share a logical 1024 x 120 grid.
inline void layoutHud(std::vector<be::Sprite>& sprites, be::Extent size, int fps, bool paused, bool wire,
                      bool explore = false, GraphicsHud graphics = {}) {
    sprites.clear();
    const float w = float(size.width), h = float(size.height);
    const float s = std::clamp(std::min(w / 1280.0f, h / 720.0f), 0.78f, 2.5f);
    const float width = w / s;
    const float height = h / s;
    const float margin = width < 1050 ? 22.0f : 36.0f;
    const auto draw = [&](float x, float y, float u, float v, float dx, float dy) {
        const auto pixel = [s](float value) { return std::round(value*s); };
        sprites.push_back({{pixel(x)/w, pixel(y)/h, pixel(dx)/w, pixel(dy)/h},
                           {u/1024, v/120, dx/1024, dy/120}});
    };
    draw(margin, 27, 0, 0, 260, 32);
    if (explore) {
        float x = margin+280;
        const auto label = [&](float u,float widthPx) {
            draw(x,27,u,0,widthPx,32);
            x+=widthPx+16;
        };
        if (graphics.ray) label(321,20);
        if (graphics.scaling!=be::DlssMode::Native)
            label(graphics.scaling==be::DlssMode::DLAA ? 399.0f : 354.0f,38);
        if (graphics.generation) label(452,52);
        if (graphics.motion) label(938,20);
        if (width>950 && !graphics.motion) {
            const auto hour = graphics.hour;
            if (hour<5.75f || hour>=18.5f) label(794,44);
            else if (hour<8.f) label(847,36);
            else if (hour>=16.5f) label(743,36);
            else label(692,28);
        }
    }

    float right = width - margin;
    const auto digits = [&](int value) {
        const auto text = std::to_string(value);
        for (auto i = text.rbegin(); i != text.rend(); ++i) {
            right -= 11;
            draw(right, 30, 12.0f*float(*i-'0'), 80, 12, 24);
        }
    };
    if (paused) {
        draw(right - 64, 30, 208, 80, 64, 24);
        right -= 64;
    } else if (fps > 0) {
        draw(right - 29, 30, 144, 80, 29, 24);
        right -= 34;
        digits(fps);
        if (graphics.generation) {
            right -= 41;
            draw(right,30,665,80,37,24);
        }
    }
    if (paused || fps > 0) {
        draw(right - 19, 30, 186, 80, 7, 24);
        right -= 32;
    }
    digits(size.height);
    draw(right - 18, 30, 120, 80, 18, 24);
    right -= 18;
    digits(size.width);

    // Keep each shortcut with its label even in a portrait window.
    const float row = height - 44;
    if (explore) {
        const float offset = width-margin-403;
        if (width < 910) {
            draw(margin,row,161,40,285,27);
        } else {
            draw(margin,row,0,40,446,27);
        }
        if (width>1240) draw((margin+446+offset-314)/2,row,301,80,314,27);
        else if (width>1090) draw((margin+446+offset-151)/2,row,301,80,151,27);
        draw(offset,row,507,40,114,27);
        draw(offset+115,row,wire ? 940.f : 622.f,40,30,27);
        draw(offset+157,row,664,40,246,27);
        return;
    }
    draw(margin, row, 0, 40, 237, 27);
    draw(margin+239, row, paused ? 455.0f : 239.0f, 40, 30, 27);
    draw(margin+289, row, 289, 40, 32, 27);
    draw(margin+323, row, wire ? 494.0f : 323.0f, 40, 30, 27);
    draw(margin+374, row, 374, 40, 65, 27);
    draw(width-margin-285, row, 598, 40, 285, 27);
}
