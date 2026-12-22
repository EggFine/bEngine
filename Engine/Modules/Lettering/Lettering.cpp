#include "Modules/Lettering/Lettering.hpp"
#include "Core/Utf8.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include <stb_truetype.h>

namespace be {
namespace {
// Pixels of an em on a sheet, and how far round a stroke its alpha still
// changes. Enough for a character of this many pixels on screen, and for one
// four times as large with its corners a little rounded.
constexpr float Em = 44;
constexpr int Reach = 5, Gap = 2;
constexpr int Largest = 2048;
constexpr float Foot = .12f; // Of an em, how far ideographs reach below the line.
} // namespace

struct Lettering::Font {
    std::vector<uint8_t> bytes;
    stbtt_fontinfo info{};
    float scale = 1; // Pixels a unit of the font.
};

Lettering::Lettering(std::vector<uint8_t> font) : font_(std::make_unique<Font>()) {
    font_->bytes = std::move(font);
    const int start = font_->bytes.empty() ? -1 : stbtt_GetFontOffsetForIndex(font_->bytes.data(), 0);
    if (start < 0 || !stbtt_InitFont(&font_->info, font_->bytes.data(), start)) throw std::runtime_error("Lettering: not a TrueType font");
    font_->scale = stbtt_ScaleForMappingEmToPixels(&font_->info, Em);
}
Lettering::~Lettering() = default;
Lettering::Lettering(Lettering&&) noexcept = default;
Lettering& Lettering::operator=(Lettering&&) noexcept = default;

bool Lettering::add(std::string_view text) {
    struct Drawing {
        char32_t character;
        int width, height;
        std::vector<uint8_t> field;
    };
    std::vector<Drawing> fresh;
    while (!text.empty()) {
        const char32_t c = utf8::take(text);
        const auto [at, first] = glyphs_.try_emplace(c);
        if (!first && at->second.drawn) continue;
        Glyph& g = at->second;
        g.drawn = true;
        const int index = stbtt_FindGlyphIndex(&font_->info, int(c));
        if (!index) { glyphs_.erase(at); continue; }
        int advance = 0, bearing = 0, w = 0, h = 0, x = 0, y = 0;
        stbtt_GetGlyphHMetrics(&font_->info, index, &advance, &bearing);
        g.advance = float(advance) * font_->scale / Em;
        uint8_t* field = stbtt_GetGlyphSDF(&font_->info, font_->scale, index, Reach, 128, 128.f / float(Reach), &w, &h, &x, &y);
        if (!field) continue; // A space.
        g.mark.low = glm::vec2(x, -(y + h)) / Em;
        g.mark.high = glm::vec2(x + w, -y) / Em;
        fresh.push_back({c, w, h, {field, field + size_t(w) * size_t(h)}});
        stbtt_FreeSDF(field, nullptr);
    }
    if (fresh.empty()) return false;

    // In rows, the tallest first.
    std::ranges::stable_sort(fresh, std::greater{}, &Drawing::height);
    size_t area = 0;
    for (const Drawing& d : fresh) area += size_t(d.width + Gap) * size_t(d.height + Gap);
    int side = 128;
    while (side < Largest && size_t(side) * size_t(side) * 9 / 10 < area) side *= 2;
    for (size_t next = 0; next < fresh.size();) {
        std::vector<uint8_t> pixels(size_t(side) * size_t(side) * 4, 255);
        for (size_t i = 3; i < pixels.size(); i += 4) pixels[i] = 0;
        int x = Gap, y = Gap, row = 0;
        const size_t before = next;
        for (; next < fresh.size(); ++next) {
            const Drawing& d = fresh[next];
            if (x + d.width + Gap > side) x = Gap, y += row + Gap, row = 0;
            if (y + d.height + Gap > side) break;
            for (int j = 0; j < d.height; ++j)
                for (int i = 0; i < d.width; ++i) pixels[(size_t(y + j) * size_t(side) + size_t(x + i)) * 4 + 3] = d.field[size_t(j) * size_t(d.width) + size_t(i)];
            Mark& m = glyphs_.at(d.character).mark;
            m.sheet = uint32_t(sheets_.size());
            m.uvLow = glm::vec2(x, y + d.height) / float(side);
            m.uvHigh = glm::vec2(x + d.width, y) / float(side);
            x += d.width + Gap, row = std::max(row, d.height);
        }
        if (next == before) throw std::runtime_error("Lettering: a character is larger than a sheet");
        Texture sheet;
        sheet.width = sheet.height = uint32_t(side);
        sheet.srgb = true;
        sheet.u = sheet.v = Wrap::Clamp;
        sheet.rgba = std::move(pixels);
        sheet.name = "Lettering " + std::to_string(sheets_.size());
        sheets_.push_back(std::move(sheet));
    }
    return true;
}

const Lettering::Glyph* Lettering::find(char32_t c) const {
    const auto at = glyphs_.find(c);
    return at == glyphs_.end() ? nullptr : &at->second;
}

Writing Lettering::line(std::string_view text, float spacing) const {
    Writing out;
    float x = 0;
    while (!text.empty()) {
        const Glyph* g = find(utf8::take(text));
        if (!g) continue;
        if (g->mark.high.x > g->mark.low.x) {
            Mark m = g->mark;
            m.low.x += x, m.high.x += x;
            out.marks.push_back(m);
        }
        x += g->advance + spacing;
    }
    out.size = {std::max(0.f, x - spacing), 1}, out.foot = Foot;
    return out;
}

Writing Lettering::column(std::string_view text, float spacing) const {
    Writing out;
    float y = 0;
    while (!text.empty()) {
        const Glyph* g = find(utf8::take(text));
        if (!g) continue;
        if (g->mark.high.x > g->mark.low.x) {
            Mark m = g->mark;
            const glm::vec2 by{.5f - g->advance * .5f, y - 1 + Foot};
            m.low += by, m.high += by;
            out.marks.push_back(m);
        }
        y -= 1 + spacing;
    }
    out.size = {1, std::max(0.f, -y - spacing)}, out.foot = out.size.y;
    return out;
}

void write(std::vector<Script>& scripts, const Writing& text, const Placement& p) {
    const glm::vec3 normal = glm::cross(p.right, p.up);
    for (const Mark& m : text.marks) {
        if (scripts.size() <= m.sheet) scripts.resize(m.sheet + 1);
        Script& s = scripts[m.sheet];
        const auto base = uint32_t(s.vertices.size());
        for (int k = 0; k < 4; ++k) {
            const bool east = k == 1 || k == 2, north = k >= 2;
            const glm::vec2 at{east ? m.high.x : m.low.x, north ? m.high.y : m.low.y};
            Vertex v{p.at + p.right * (at.x * p.size * p.squeeze) + p.up * (at.y * p.size), normal, p.colour};
            v.uv = {east ? m.uvHigh.x : m.uvLow.x, north ? m.uvHigh.y : m.uvLow.y};
            v.uv1 = v.uv;
            v.tangent = glm::vec4(p.right, 1);
            s.vertices.push_back(v);
        }
        for (const uint32_t k : {0u, 1u, 2u, 0u, 2u, 3u}) s.indices.push_back(base + k);
    }
}

Placement fitted(const Writing& text, glm::vec3 corner, glm::vec3 right, glm::vec3 up, float width, float height, float along, float least) {
    Placement p;
    p.right = right, p.up = up;
    const glm::vec2 size = glm::max(text.size, glm::vec2(1e-3f));
    p.size = std::min(height / size.y, width / (size.x * least));
    p.squeeze = std::min(1.f, width / (size.x * p.size));
    p.at = corner + right * ((width - size.x * p.size * p.squeeze) * along) + up * ((height - size.y * p.size) * .5f + text.foot * p.size);
    return p;
}

} // namespace be
