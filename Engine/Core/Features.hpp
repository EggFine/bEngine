#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

namespace be {
// A row stores the prerequisites of the bit at the same index.
// The fixed point also permits mutually dependent groups.
template <std::size_t N> struct Features {
    using Mask = std::uint32_t;
    static_assert(N > 0 && N <= 32);
    static constexpr Mask all = ~Mask{} >> (32 - N);
    std::array<Mask, N> needs{};
    constexpr Mask include(Mask value) const {
        value &= all;
        for (;;) {
            const Mask old = value;
            for (std::size_t i = 0; i < N; ++i)
                if (value & (Mask{1} << i)) value |= needs[i] & all;
            if (value == old) return value;
        }
    }
    constexpr Mask exclude(Mask value, Mask removed) const {
        value &= all & ~removed;
        for (;;) {
            const Mask old = value;
            for (std::size_t i = 0; i < N; ++i)
                if ((needs[i] & all & ~value) != 0) value &= ~(Mask{1} << i);
            if (value == old) return value;
        }
    }
    constexpr bool valid(Mask value) const { return value == include(value); }
};
} // namespace be
