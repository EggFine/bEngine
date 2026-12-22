#pragma once

#include "Scene/Mesh.hpp"

#include <map>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

// Writing in a world: on road signs and shop boards, on notices and in
// diaries. Glyphs are drawn from a font when a text first needs them, onto
// sheets shared by everything written with them, and a text is one quad a
// character. A world with ten thousand signs so needs a sheet or two and no
// texture of its own for any of them. Apart from the atlas of an interface.
//
// Nothing here touches the renderer. A sheet is a white texture whose alpha
// tells how far a point lies inside a stroke, one half on its edge: give it a
// material with AlphaMode::Coverage, or Mask, and a cutoff of one half. The
// colour of a text is that of its vertices.
namespace be {

// One character of a text. Sizes are in ems, the height of the font: x along
// the line from where it starts, y up from the line it stands on.
struct Mark {
    uint32_t sheet = 0;
    glm::vec2 low{}, high{};     // The lower left and upper right corner.
    glm::vec2 uvLow{}, uvHigh{}; // There.
};
struct Writing {
    std::vector<Mark> marks;
    // The box it takes up, from x = 0 to the right, and how far its origin lies
    // above the foot of that box: a little for a line, all of it for a column.
    glm::vec2 size{};
    float foot = 0;
};

// The triangles of what is written on one sheet.
struct Script {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
};

// Text is UTF-8, and anything else throws.
class Lettering {
public:
    // The bytes of a TrueType font of one weight. Throws if they are not.
    explicit Lettering(std::vector<uint8_t> font);
    ~Lettering();
    Lettering(Lettering&&) noexcept;
    Lettering& operator=(Lettering&&) noexcept;

    // Draws the characters of a text that it has not drawn yet onto a
    // new sheet, or onto several. Takes about a millisecond each, so hand it
    // all the names of a region at once, away from the main thread. Says
    // whether there are new sheets.
    bool add(std::string_view text);
    // For Renderer::addTexture. A sheet never changes, and its pixels may be
    // moved away.
    [[nodiscard]] std::vector<Texture>& sheets() { return sheets_; }

    // One line, or a column read downwards. Characters that were never added and
    // those the font lacks are left out.
    [[nodiscard]] Writing line(std::string_view text, float spacing = 0) const;
    [[nodiscard]] Writing column(std::string_view text, float spacing = 0) const;

private:
    struct Font;
    struct Glyph {
        Mark mark;
        float advance = 0;
        bool drawn = false;
    };
    const Glyph* find(char32_t) const;

    std::unique_ptr<Font> font_;
    std::map<char32_t, Glyph> glyphs_;
    std::vector<Texture> sheets_;
};

// Where a text goes: on the plane of the unit vectors `right` and `up`, seen
// from right x up. `at` is its origin, and an em is `size` metres high and
// `size * squeeze` wide.
struct Placement {
    glm::vec3 at{}, right{1, 0, 0}, up{0, 1, 0};
    float size = .1f, squeeze = 1;
    glm::vec4 colour{0, 0, 0, 1}; // Linear.
};
// Appends it to the scripts, one for every sheet.
void write(std::vector<Script>&, const Writing&, const Placement&);

// As large as fits a rectangle, which is given by its lower left corner. A long
// text is squeezed to no less than `least` of its width before it gets smaller.
// `along` says where it goes if there is room left: 0 to the left, 1 to the right.
Placement fitted(const Writing&, glm::vec3 corner, glm::vec3 right, glm::vec3 up, float width, float height, float along = .5f, float least = .75f);

} // namespace be
