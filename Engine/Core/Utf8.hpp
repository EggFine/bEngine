#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>

namespace be::utf8 {

// Consume exactly one Unicode scalar value. Text and script errors must agree
// on boundaries, including when a partial character is written during a reload.
inline char32_t take(std::string_view& s) {
    if (s.empty()) throw std::invalid_argument("Unexpected end of UTF-8");
    const auto lead = static_cast<uint8_t>(s.front());
    s.remove_prefix(1);
    if (lead < 0x80) return lead;
    if (lead < 0xc2 || lead > 0xf4) throw std::invalid_argument("Invalid UTF-8 lead byte");
    const int tail = lead < 0xe0 ? 1 : lead < 0xf0 ? 2 : 3;
    char32_t cp = lead & (0x3f >> tail);
    for (int i = 0; i < tail; ++i) {
        if (s.empty() || (s.front() & 0xc0) != 0x80)
            throw std::invalid_argument("Invalid UTF-8 continuation");
        cp = (cp << 6) | (s.front() & 0x3f);
        s.remove_prefix(1);
    }
    if ((tail == 2 && cp < 0x800) || (tail == 3 && cp < 0x10000) ||
        (cp >= 0xd800 && cp <= 0xdfff) || cp > 0x10ffff)
        throw std::invalid_argument("Invalid Unicode scalar");
    return cp;
}

inline size_t count(std::string_view s) {
    size_t n = 0;
    while (!s.empty()) {
        take(s);
        ++n;
    }
    return n;
}

inline std::string excerpt(std::string_view text, size_t limit) {
    auto tail = text;
    for (size_t n = 0; n < limit && !tail.empty(); ++n) take(tail);
    return std::string(text.substr(0, text.size() - tail.size())) + (tail.empty() ? "" : "…");
}

} // namespace be::utf8
