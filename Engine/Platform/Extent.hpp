#pragma once

namespace be {

struct Extent {
    int width;
    int height;
    bool operator==(const Extent&) const = default;
};

} // namespace be
