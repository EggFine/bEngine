#include "Core/File.hpp"
#include "Renderer/Renderer2D.hpp"
#include "Core/Utf8.hpp"
#ifdef BENGINE_MIXED
#include "Renderer/Layer3D.hpp"
#ifdef BE_CANVAS_D3D11
#include "RHI/Presentation/Windows/CanvasPass.hpp"
#endif
#endif

#include <SDL3/SDL.h>
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include <stb_truetype.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <map>
#include <stdexcept>
#include <unordered_map>
#include <vector>

namespace be {
namespace {
using Surface = std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)>;
using TexturePtr = std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)>;
using RendererPtr = std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)>;

SDL_Renderer* canvasDevice(SDL_Window* window) {
#ifdef BE_CANVAS_D3D11
    // Deferred contexts require a device without D3D11_CREATE_DEVICE_SINGLETHREADED.
    // Respect explicit application hints and leave the global hint as we found it.
    const bool changed=!SDL_GetHint(SDL_HINT_RENDER_DIRECT3D_THREADSAFE) &&
        SDL_SetHint(SDL_HINT_RENDER_DIRECT3D_THREADSAFE,"1");
    SDL_Renderer* renderer=SDL_CreateRenderer(window,nullptr);
    if(changed)SDL_ResetHint(SDL_HINT_RENDER_DIRECT3D_THREADSAFE);
    return renderer;
#else
    return SDL_CreateRenderer(window,nullptr);
#endif
}

void check(bool ok) {
    if (!ok) throw std::runtime_error(SDL_GetError());
}

SDL_FRect rect(Rect2D r) { return {r.x, r.y, r.w, r.h}; }

SDL_Vertex vertex(Point2D p, Color2D c) {
    return {{p.x, p.y}, {c.r / 255.f, c.g / 255.f, c.b / 255.f, c.a / 255.f}, {}};
}

void tint(SDL_Texture* t, Color2D c) {
    check(SDL_SetTextureColorMod(t, c.r, c.g, c.b) && SDL_SetTextureAlphaMod(t, c.a));
}

constexpr int atlasSize = 1024;
struct Glyph {
    SDL_Texture* texture{};
    SDL_FRect src{};
    int left{}, top{};
    float advance{};
};

struct Font {
    std::vector<unsigned char> data;
    stbtt_fontinfo face{};
    std::vector<TexturePtr> atlases;
    std::unordered_map<uint64_t, Glyph> glyphs;
    int penX{}, penY{}, row{};

    explicit Font(const std::filesystem::path& file) {
        std::ifstream in(file, std::ios::binary | std::ios::ate);
        const auto size = in.tellg();
        if (size < 12 || size > 128 * 1024 * 1024) throw std::runtime_error("Cannot read font");
        data.resize(static_cast<size_t>(size));
        in.seekg(0);
        if (!in.read(reinterpret_cast<char*>(data.data()), size) || !stbtt_InitFont(&face, data.data(), 0))
            throw std::runtime_error("Cannot initialize TrueType font");
    }

    float advance(char32_t cp, int size) const {
        const auto cached = glyphs.find((uint64_t(size) << 32) | cp);
        if (cached != glyphs.end()) return cached->second.advance;
        int units;
        stbtt_GetCodepointHMetrics(&face, int(cp), &units, nullptr);
        return units * stbtt_ScaleForMappingEmToPixels(&face, float(size));
    }

    const Glyph& get(SDL_Renderer* renderer, char32_t cp, int size) {
        const uint64_t key = (uint64_t(size) << 32) | cp;
        if (auto it = glyphs.find(key); it != glyphs.end()) return it->second;
        Glyph g;
        const int index = stbtt_FindGlyphIndex(&face, int(cp));
        const float scale = stbtt_ScaleForMappingEmToPixels(&face, float(size));
        int advance, right, bottom;
        stbtt_GetGlyphHMetrics(&face, index, &advance, nullptr);
        g.advance = advance * scale;
        stbtt_GetGlyphBitmapBox(&face, index, scale, scale, &g.left, &g.top, &right, &bottom);
        const int w = right - g.left, h = bottom - g.top;
        if (w > 0 && h > 0) {
            if (w + 2 > atlasSize || h + 2 > atlasSize) throw std::runtime_error("Glyph too large");
            if (penX + w + 2 > atlasSize) { penX = 0; penY += row; row = 0; }
            if (atlases.empty() || penY + h + 2 > atlasSize) {
                TexturePtr page(SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32,
                    SDL_TEXTUREACCESS_STATIC, atlasSize, atlasSize), SDL_DestroyTexture);
                check(page && SDL_SetTextureBlendMode(page.get(), SDL_BLENDMODE_BLEND));
                atlases.push_back(std::move(page));
                penX = penY = row = 0;
            }
            g.texture = atlases.back().get();
            g.src = {float(penX + 1), float(penY + 1), float(w), float(h)};
            const SDL_Rect area{penX, penY, w + 2, h + 2};
            // A one-pixel transparent white gutter prevents dark filtering seams.
            std::vector<Uint8> mask(w * h);
            stbtt_MakeGlyphBitmap(&face, mask.data(), w, h, w, scale, scale, index);
            std::vector<Uint8> rgba(area.w * area.h * 4, 255);
            for (int y = 0; y < area.h; ++y) {
                for (int x = 0; x < area.w; ++x) {
                    rgba[4 * (y * area.w + x) + 3] = (x && y && x <= w && y <= h)
                        ? mask[(y - 1) * w + x - 1] : 0;
                }
            }
            check(SDL_UpdateTexture(g.texture, &area, rgba.data(), 4 * area.w));
            penX += area.w;
            row = std::max(row, area.h);
        }
        return glyphs.emplace(key, g).first->second;
    }
};

bool closing(char32_t c) {
    return std::u32string_view(U"。，、？！：；》」』】）…”’.,?!").find(c) != std::u32string_view::npos;
}

bool opening(char32_t c) {
    return std::u32string_view(U"《「『【（“‘").find(c) != std::u32string_view::npos;
}
} // namespace

struct Renderer2D::Impl {
    RendererPtr device;
    std::map<std::string, TexturePtr, std::less<>> images;
    std::unique_ptr<Font> font;
#ifdef BENGINE_MIXED
    LayerBuffer scratch;
    bool gpuLayer{};
#ifdef BE_CANVAS_D3D11
    CanvasPass pass;
#endif
#endif

    Impl(Window& window, Extent canvas)
        : device(canvasDevice(window.handle()), SDL_DestroyRenderer) {
        check(device && SDL_SetRenderLogicalPresentation(device.get(), canvas.width, canvas.height,
            SDL_LOGICAL_PRESENTATION_LETTERBOX) && SDL_SetRenderDrawBlendMode(device.get(), SDL_BLENDMODE_BLEND));
    }

    SDL_Texture* find(std::string_view id) const {
        const auto it = images.find(id);
        if (it == images.end()) throw std::runtime_error("Unknown image: " + std::string(id));
        return it->second.get();
    }

    Point2D layout(std::string_view s, Point2D pos, TextStyle style, float wrap, size_t visible) {
        if (!font || style.size <= 0 || style.size > 512) throw std::invalid_argument("Invalid font or size");
        const float height = style.lineHeight > 0 ? style.lineHeight : style.size * 1.4f;
        const float baseline = std::round(style.size * .88f);
        float x = 0, y = 0, width = 0;
        size_t index = 0;
        SDL_Texture* tinted = nullptr;
        while (!s.empty()) {
            const char32_t cp = utf8::take(s);
            // Layout of hidden or measured text must not upload an entire
            // script's worth of glyphs to the GPU during validation.
            const auto* glyph = cp != '\n' && index < visible ? &font->get(device.get(), cp, style.size) : nullptr;
            const float advance = glyph ? glyph->advance : font->advance(cp, style.size);
            float needed = advance;
            if (wrap > 0 && !s.empty()) {
                auto rest = s;
                const auto next = utf8::take(rest);
                if (opening(cp) || closing(next))
                    needed += style.tracking + font->advance(next, style.size);
            }
            if (cp == '\n' || (wrap > 0 && x > 0 && x + needed > wrap && !closing(cp))) {
                x = 0;
                y += height;
            }
            if (cp != '\n') {
                if (glyph && glyph->texture) {
                    const auto& g = *glyph;
                    const SDL_FRect dest{std::round(pos.x + x) + g.left,
                        std::round(pos.y + y + baseline) + g.top, g.src.w, g.src.h};
                    if (g.texture != tinted) {
                        tint(g.texture, style.color);
                        tinted = g.texture;
                    }
                    check(SDL_RenderTexture(device.get(), g.texture, &g.src, &dest));
                }
                x += advance;
                width = std::max(width, x);
                x += style.tracking;
            }
            ++index;
        }
        return {width, index ? y + height : 0};
    }
};

Renderer2D::Renderer2D(Window& w, Extent canvas) : impl_(std::make_unique<Impl>(w, canvas)) {}
Renderer2D::~Renderer2D() = default;

Point2D Renderer2D::fromWindow(float x, float y) const {
    Point2D p;
    check(SDL_RenderCoordinatesFromWindow(impl_->device.get(), x, y, &p.x, &p.y));
    return p;
}

void Renderer2D::begin(Color2D c) {
    auto* d = impl_->device.get();
    check(SDL_SetRenderDrawColor(d, c.r, c.g, c.b, c.a) && SDL_RenderClear(d));
}

void Renderer2D::present() {
    check(SDL_RenderPresent(impl_->device.get()));
}

void Renderer2D::capture(const std::filesystem::path& file) const {
    Surface frame(SDL_RenderReadPixels(impl_->device.get(), nullptr), SDL_DestroySurface);
    check(frame && SDL_SavePNG(frame.get(), pathText(file).c_str()));
}

void Renderer2D::loadImage(std::string id, const std::filesystem::path& file) {
    Surface surface(SDL_LoadPNG(pathText(file).c_str()), SDL_DestroySurface);
    check(bool(surface));
    TexturePtr texture(SDL_CreateTextureFromSurface(impl_->device.get(), surface.get()), SDL_DestroyTexture);
    check(texture && SDL_SetTextureBlendMode(texture.get(), SDL_BLENDMODE_BLEND));
    impl_->images.insert_or_assign(std::move(id), std::move(texture));
}

#ifdef BENGINE_MIXED
bool Renderer2D::lastLayerOnGpu() const {return impl_->gpuLayer;}

void Renderer2D::render3D(std::string id, Extent size, const Layer3D& scene) {
    impl_->gpuLayer=false;
    if (size.width<1 || size.height<1 || size.width>4096 || size.height>4096)
        throw std::invalid_argument("Invalid 3D layer extent");
    const auto found = impl_->images.find(id);
    auto* old = found == impl_->images.end() ? nullptr : found->second.get();
    const bool matching=old && old->format==SDL_PIXELFORMAT_RGBA32 && old->w==size.width && old->h==size.height;
    const bool target=matching && SDL_GetNumberProperty(SDL_GetTextureProperties(old),
        SDL_PROP_TEXTURE_ACCESS_NUMBER, -1)==SDL_TEXTUREACCESS_TARGET;
#ifdef BE_CANVAS_D3D11
    auto* renderer=impl_->device.get();
    if (scene.preferGpu && SDL_GetPointerProperty(SDL_GetRendererProperties(renderer),
        SDL_PROP_RENDERER_D3D11_DEVICE_POINTER,nullptr)) {
        TexturePtr created(nullptr,SDL_DestroyTexture);
        if(!target)created.reset(SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32,
            SDL_TEXTUREACCESS_TARGET,size.width,size.height));
        auto* texture=target?old:created.get();
        if(texture && SDL_SetTextureBlendMode(texture,SDL_BLENDMODE_BLEND) && impl_->pass.render(renderer,texture,scene)){
            if(created)impl_->images.insert_or_assign(std::move(id),std::move(created));
            impl_->gpuLayer=true;
            return;
        }
    }
#endif
    const auto rgba=impl_->scratch.render(size,scene);
    if (matching && !target) {
        check(SDL_UpdateTexture(old, nullptr, rgba.data(), 4 * size.width));
        return;
    }
    TexturePtr texture(SDL_CreateTexture(impl_->device.get(), SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING,
                                         size.width, size.height), SDL_DestroyTexture);
    check(texture && SDL_SetTextureBlendMode(texture.get(), SDL_BLENDMODE_BLEND) &&
          SDL_UpdateTexture(texture.get(), nullptr, rgba.data(), 4 * size.width));
    impl_->images.insert_or_assign(std::move(id), std::move(texture));
}
#endif

void Renderer2D::unloadImage(std::string_view id) {
    auto it = impl_->images.find(id);
    if (it != impl_->images.end()) impl_->images.erase(it);
}

Extent Renderer2D::imageSize(std::string_view id) const {
    auto* t = impl_->find(id);
    return {t->w, t->h};
}

void Renderer2D::image(std::string_view id, Rect2D dest, Color2D color, double degrees,
                       bool mirror, std::optional<Rect2D> source) {
    auto* t = impl_->find(id);
    const auto to = rect(dest);
    const auto from = rect(source.value_or(Rect2D{}));
    tint(t, color);
    check(SDL_RenderTextureRotated(impl_->device.get(), t, source ? &from : nullptr, &to, degrees,
                                   nullptr, mirror ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE));
}

void Renderer2D::fill(Rect2D r, Color2D c) {
    auto* d = impl_->device.get();
    const auto area = rect(r);
    check(SDL_SetRenderDrawColor(d, c.r, c.g, c.b, c.a) && SDL_RenderFillRect(d, &area));
}

void Renderer2D::gradient(Rect2D r, Color2D top, Color2D bottom) {
    const SDL_Vertex v[] = {vertex({r.x, r.y}, top), vertex({r.x + r.w, r.y}, top),
        vertex({r.x, r.y + r.h}, bottom), vertex({r.x + r.w, r.y + r.h}, bottom)};
    constexpr int indices[]{0, 1, 2, 2, 1, 3};
    check(SDL_RenderGeometry(impl_->device.get(), nullptr, v, 4, indices, 6));
}

void Renderer2D::gradient(Rect2D r, Color2D tl, Color2D tr, Color2D bl, Color2D br) {
    // Interpolate along both edges. One large pair of triangles would leave
    // a visible diagonal across a gradient that fades in two directions.
    constexpr int strips = 24;
    std::array<SDL_Vertex, 2 * (strips + 1)> vertices;
    std::array<int, 6 * strips> indices;
    const auto color = [](Color2D a, Color2D b, float t) {
        return Color2D{uint8_t(std::lerp(float(a.r),float(b.r),t)), uint8_t(std::lerp(float(a.g),float(b.g),t)),
                       uint8_t(std::lerp(float(a.b),float(b.b),t)), uint8_t(std::lerp(float(a.a),float(b.a),t))};
    };
    for (int i = 0; i <= strips; ++i) {
        const float t = float(i) / strips, x = r.x + r.w * t;
        const int n = 2 * i;
        vertices[n] = vertex({x, r.y}, color(tl,tr,t));
        vertices[n+1] = vertex({x, r.y+r.h}, color(bl,br,t));
        if (i == strips) break;
        const int quad[]{n,n+2,n+1,n+1,n+2,n+3};
        std::copy_n(quad, 6, indices.begin() + i*6);
    }
    check(SDL_RenderGeometry(impl_->device.get(), nullptr, vertices.data(), int(vertices.size()),
                             indices.data(), int(indices.size())));
}

void Renderer2D::line(Point2D a, Point2D b, Color2D c) {
    auto* d = impl_->device.get();
    check(SDL_SetRenderDrawColor(d, c.r, c.g, c.b, c.a) && SDL_RenderLine(d, a.x, a.y, b.x, b.y));
}

void Renderer2D::triangle(Point2D a, Point2D b, Point2D c, Color2D color) {
    const SDL_Vertex v[] = {vertex(a, color), vertex(b, color), vertex(c, color)};
    check(SDL_RenderGeometry(impl_->device.get(), nullptr, v, 3, nullptr, 0));
}

void Renderer2D::setFont(const std::filesystem::path& path) {
    impl_->font = std::make_unique<Font>(path);
}

bool Renderer2D::hasGlyph(char32_t cp) const {
    return impl_->font && stbtt_FindGlyphIndex(&impl_->font->face, int(cp)) != 0;
}

Point2D Renderer2D::measure(std::string_view s, TextStyle style, float wrap) {
    return impl_->layout(s, {}, style, wrap, 0);
}

void Renderer2D::text(std::string_view s, Point2D position, TextStyle style, float wrap, size_t visible) {
    impl_->layout(s, position, style, wrap, visible);
}

} // namespace be
