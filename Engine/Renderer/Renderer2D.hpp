#pragma once

#include "Platform/Window.hpp"
#include "UI/Navigation.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string_view>

namespace be {

struct Point2D { float x{}, y{}; };
struct Rect2D {
    float x{}, y{}, w{}, h{};
    bool contains(Point2D p) const {
        return ui::contains(x, y, w, h, p.x, p.y);
    }
};
struct Color2D {
    uint8_t r = 255, g = 255, b = 255, a = 255;
};
struct TextStyle {
    int size = 24; // Logical em in pixels.
    Color2D color;
    float tracking = 0, lineHeight = 0;
};

// Main thread. Draws in submission order, in a letterboxed logical canvas.
// Create on a non-Vulkan Window. The window must outlive this renderer.
class Renderer2D final {
public:
    Renderer2D(Window&, Extent canvas);
    ~Renderer2D();
    Point2D fromWindow(float x, float y) const;
    void begin(Color2D clear = {0, 0, 0});
    void present();
    void capture(const std::filesystem::path&) const; // Before present().

    void loadImage(std::string id, const std::filesystem::path& png);
#ifdef BENGINE_MIXED
    // Rasterize a depth-tested, transparent mesh layer. Draw it anywhere in the
    // same command stream with image(). Source objects need only live through this call.
    void render3D(std::string id, Extent pixels, const struct Layer3D&);
    [[nodiscard]] bool lastLayerOnGpu() const;
#endif
    void unloadImage(std::string_view id);
    Extent imageSize(std::string_view id) const;
    void image(std::string_view id, Rect2D dest, Color2D tint = {},
               double degrees = 0, bool mirror = false, std::optional<Rect2D> source = {});
    void fill(Rect2D, Color2D);
    void gradient(Rect2D, Color2D top, Color2D bottom);
    void gradient(Rect2D, Color2D topLeft, Color2D topRight, Color2D bottomLeft, Color2D bottomRight);
    void line(Point2D start, Point2D end, Color2D);
    void triangle(Point2D a, Point2D b, Point2D c, Color2D);

    // Glyphs are cached on demand. Measure and draw use the same line breaks.
    // 'visible' limits the revealed Unicode scalars without reflowing text.
    void setFont(const std::filesystem::path& ttf);
    bool hasGlyph(char32_t codepoint) const;
    Point2D measure(std::string_view, TextStyle, float wrap = 0);
    void text(std::string_view, Point2D origin, TextStyle, float wrap = 0,
              size_t visible = std::string_view::npos);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace be
