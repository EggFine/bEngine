#include "Assets/TextureCook.hpp"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <memory>
#include <bit>
#include <cmath>
#include <cstring>
#include <exception>
#include <fstream>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>

namespace be {
namespace {

// Bump when the encoder or the file layout changes, so old cache entries miss.
constexpr uint32_t CookVersion = 1;

constexpr uint8_t Weights2[4]{0, 21, 43, 64};
constexpr uint8_t Weights3[8]{0, 9, 18, 27, 37, 46, 55, 64};
constexpr uint8_t Weights4[16]{0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};

// BC7 two-subset partitions and the anchor pixel of the second subset, as the
// format defines them. Tests check them against the GPU's own decoder.
constexpr const char* Partition2Text[64]{
    "0011001100110011", "0001000100010001", "0111011101110111", "0001001100110111",
    "0000000100010011", "0011011101111111", "0001001101111111", "0000000100110111",
    "0000000000010011", "0011011111111111", "0000000101111111", "0000000000010111",
    "0001011111111111", "0000000011111111", "0000111111111111", "0000000000001111",
    "0000100011101111", "0111000100000000", "0000000010001110", "0111001100010000",
    "0011000100000000", "0000100011001110", "0000000010001100", "0111001100110001",
    "0011000100010000", "0000100010001100", "0110011001100110", "0011011001101100",
    "0001011111101000", "0000111111110000", "0111000110001110", "0011100110011100",
    "0101010101010101", "0000111100001111", "0101101001011010", "0011001111001100",
    "0011110000111100", "0101010110101010", "0110100101101001", "0101101010100101",
    "0111001111001110", "0001001111001000", "0011001001001100", "0011101111011100",
    "0110100110010110", "0011110011000011", "0110011010011001", "0000011001100000",
    "0100111001000000", "0010011100100000", "0000001001110010", "0000010011100100",
    "0110110010010011", "0011011011001001", "0110001110011100", "0011100111000110",
    "0110110011001001", "0110001100111001", "0111111010000001", "0001100011100111",
    "0000111100110011", "0011001111110000", "0010001011101110", "0100010001110111",
};
constexpr uint8_t Anchor2[64]{
    15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15,
    15, 2,  8,  2,  2,  8,  8,  15, 2,  8,  2,  2,  8,  8,  2,  2,
    15, 15, 6,  8,  2,  8,  15, 15, 2,  8,  2,  2,  2,  15, 15, 6,
    6,  2,  6,  8,  15, 15, 2,  2,  15, 15, 15, 15, 15, 2,  2,  15,
};
int subsetOf(int partition, int pixel) { return Partition2Text[partition][pixel] - '0'; }

// Values here are never negative, so adding a half rounds to nearest.
inline int roundUp(float v) { return int(v + .5f); }
int interpolate(int a, int b, int w) { return ((64 - w) * a + w * b + 32) >> 6; }
// Replicates the top bits into the low ones, as the decoder does.
int expand(int v, int bits) { return bits >= 8 ? v : (v << (8 - bits)) | (v >> (2 * bits - 8)); }

struct BitWriter {
    uint64_t word[2]{};
    int at = 0;
    void put(uint32_t v, int n) {
        const uint64_t bits = uint64_t(v) & ((1ull << n) - 1);
        word[at >> 6] |= bits << (at & 63);
        if ((at & 63) + n > 64) word[1] |= bits >> (64 - (at & 63));
        at += n;
    }
    std::array<uint8_t, 16> bytes() const {
        std::array<uint8_t, 16> out;
        std::memcpy(out.data(), word, 16);
        return out;
    }
};
struct BitReader {
    std::span<const uint8_t, 16> in;
    int at = 0;
    uint32_t get(int n) {
        uint32_t v = 0;
        for (int i = 0; i < n; ++i, ++at) v |= uint32_t(in[size_t(at >> 3)] >> (at & 7) & 1u) << i;
        return v;
    }
};

Block decodeBc7(std::span<const uint8_t, 16> bytes) {
    BitReader r{bytes};
    int mode = 0;
    while (mode < 8 && !r.get(1)) ++mode;
    Block out{};
    if (mode == 6) {
        int e[2][4];
        for (int c = 0; c < 4; ++c)
            for (int k = 0; k < 2; ++k) e[k][c] = int(r.get(7));
        const int p[2]{int(r.get(1)), int(r.get(1))};
        for (int k = 0; k < 2; ++k)
            for (int c = 0; c < 4; ++c) e[k][c] = (e[k][c] << 1) | p[k];
        for (int i = 0; i < 16; ++i) {
            const int w = Weights4[r.get(i == 0 ? 3 : 4)];
            for (int c = 0; c < 4; ++c) out[size_t(4 * i + c)] = uint8_t(interpolate(e[0][c], e[1][c], w));
        }
    } else if (mode == 1) {
        const int partition = int(r.get(6));
        int e[4][3];
        for (int c = 0; c < 3; ++c)
            for (int k = 0; k < 4; ++k) e[k][c] = int(r.get(6));
        const int p[2]{int(r.get(1)), int(r.get(1))};
        for (int k = 0; k < 4; ++k)
            for (int c = 0; c < 3; ++c) e[k][c] = expand((e[k][c] << 1) | p[k / 2], 7);
        for (int i = 0; i < 16; ++i) {
            const int s = subsetOf(partition, i);
            const bool anchor = i == 0 || i == Anchor2[partition];
            const int w = Weights3[r.get(anchor ? 2 : 3)];
            for (int c = 0; c < 3; ++c) out[size_t(4 * i + c)] = uint8_t(interpolate(e[2 * s][c], e[2 * s + 1][c], w));
            out[size_t(4 * i + 3)] = 255;
        }
    } else if (mode == 3) {
        const int partition = int(r.get(6));
        int e[4][3];
        for (int c = 0; c < 3; ++c)
            for (int k = 0; k < 4; ++k) e[k][c] = int(r.get(7));
        int p[4];
        for (auto& b : p) b = int(r.get(1));
        for (int k = 0; k < 4; ++k)
            for (int c = 0; c < 3; ++c) e[k][c] = (e[k][c] << 1) | p[k];
        for (int i = 0; i < 16; ++i) {
            const int s = subsetOf(partition, i);
            const bool anchor = i == 0 || i == Anchor2[partition];
            const int w = Weights2[r.get(anchor ? 1 : 2)];
            for (int c = 0; c < 3; ++c) out[size_t(4 * i + c)] = uint8_t(interpolate(e[2 * s][c], e[2 * s + 1][c], w));
            out[size_t(4 * i + 3)] = 255;
        }
    } else if (mode == 5) {
        const int rotation = int(r.get(2));
        int c[2][3], a[2];
        for (int ch = 0; ch < 3; ++ch)
            for (int k = 0; k < 2; ++k) c[k][ch] = expand(int(r.get(7)), 7);
        for (int k = 0; k < 2; ++k) a[k] = int(r.get(8));
        int ci[16], ai[16];
        for (int i = 0; i < 16; ++i) ci[i] = int(r.get(i == 0 ? 1 : 2));
        for (int i = 0; i < 16; ++i) ai[i] = int(r.get(i == 0 ? 1 : 2));
        for (int i = 0; i < 16; ++i) {
            for (int ch = 0; ch < 3; ++ch) out[size_t(4 * i + ch)] = uint8_t(interpolate(c[0][ch], c[1][ch], Weights2[ci[i]]));
            out[size_t(4 * i + 3)] = uint8_t(interpolate(a[0], a[1], Weights2[ai[i]]));
            if (rotation) std::swap(out[size_t(4 * i + 3)], out[size_t(4 * i + rotation - 1)]);
        }
    } else {
        throw std::invalid_argument("BC7 block uses a mode bEngine does not write");
    }
    return out;
}

void decodeBc4(const uint8_t* b, uint8_t* out, int stride) {
    const int e0 = b[0], e1 = b[1];
    int palette[8]{e0, e1};
    if (e0 > e1) {
        for (int k = 1; k < 7; ++k) palette[k + 1] = ((7 - k) * e0 + k * e1 + 3) / 7;
    } else {
        for (int k = 1; k < 5; ++k) palette[k + 1] = ((5 - k) * e0 + k * e1 + 2) / 5;
        palette[6] = 0;
        palette[7] = 255;
    }
    uint64_t bits = 0;
    for (int i = 0; i < 6; ++i) bits |= uint64_t(b[2 + i]) << (8 * i);
    for (int i = 0; i < 16; ++i) out[i * stride] = uint8_t(palette[bits >> (3 * i) & 7]);
}


// ---------------------------------------------------------------- BC7 encoding

enum class PBits { None, Shared, Each };
struct Format {
    int channels, bits;
    PBits pbits;
    const uint8_t* weights;
    int levels;
};
// Nearest weight index for each position along a line, in 1/64 steps.
using Nearest = std::array<uint8_t, 65>;
Nearest nearestTable(const uint8_t* weights, int levels) {
    Nearest t{};
    for (int w = 0, k = 0; w <= 64; ++w) {
        while (k + 1 < levels && std::abs(weights[k + 1] - w) <= std::abs(weights[k] - w)) ++k;
        t[size_t(w)] = uint8_t(k);
    }
    return t;
}
const Nearest& nearestFor(const uint8_t* weights) {
    static const Nearest n2 = nearestTable(Weights2, 4), n3 = nearestTable(Weights3, 8), n4 = nearestTable(Weights4, 16);
    return weights == Weights2 ? n2 : weights == Weights3 ? n3 : n4;
}
constexpr Format Mode6Format{4, 7, PBits::Each, Weights4, 16};
constexpr Format Mode1Format{3, 6, PBits::Shared, Weights3, 8};
constexpr Format Mode3Format{3, 7, PBits::Each, Weights2, 4};
constexpr Format Mode5Color{3, 7, PBits::None, Weights2, 4};
constexpr Format Mode5Alpha{1, 8, PBits::None, Weights2, 4};

// Endpoints and indices of one subset, fitted to its pixels.
struct Line {
    int q[2][4]{}; // Stored endpoint bits per channel.
    int p[2]{};    // P-bits per endpoint (equal when shared).
    int e[2][4]{}; // Expanded 8-bit endpoints.
    uint8_t index[16]{};
    int error = INT32_MAX;
};

int quantize(float v, int bits, int p, PBits mode, int& stored) {
    const int top = (1 << bits) - 1;
    const auto value = [&](int q) { return mode == PBits::None ? expand(q, bits) : expand((q << 1) | p, bits + 1); };
    int guess = mode == PBits::None ? roundUp(v * float(top) / 255.f)
                                    : roundUp(std::max(0.f, (v * float((top << 1) | 1) / 255.f - float(p)) * .5f));
    const int target = roundUp(v);
    int best = INT32_MAX, out = 0;
    for (int q = std::max(0, guess - 1); q <= std::min(top, guess + 1); ++q) {
        const int d = std::abs(value(q) - target);
        if (d < best) { best = d; stored = q; out = value(q); }
    }
    return out;
}

// pixels: count members of 4 channels each, already gathered.
Line fitLine(const int (*px)[4], int count, const Format& f) {
    const int n = f.channels;
    float mean[4]{}, lo[4], hi[4];
    for (int c = 0; c < n; ++c) { lo[c] = 255; hi[c] = 0; }
    for (int i = 0; i < count; ++i)
        for (int c = 0; c < n; ++c) {
            mean[c] += float(px[i][c]);
            lo[c] = std::min(lo[c], float(px[i][c]));
            hi[c] = std::max(hi[c], float(px[i][c]));
        }
    for (int c = 0; c < n; ++c) mean[c] /= float(count);
    float cov[4][4]{};
    for (int i = 0; i < count; ++i)
        for (int a = 0; a < n; ++a)
            for (int b = a; b < n; ++b) cov[a][b] += (float(px[i][a]) - mean[a]) * (float(px[i][b]) - mean[b]);
    for (int a = 0; a < n; ++a)
        for (int b = 0; b < a; ++b) cov[a][b] = cov[b][a];
    float axis[4]{};
    for (int c = 0; c < n; ++c) axis[c] = hi[c] - lo[c] + 1e-3f;
    for (int it = 0; it < 4; ++it) {
        float next[4]{}, len = 0;
        for (int a = 0; a < n; ++a) {
            for (int b = 0; b < n; ++b) next[a] += cov[a][b] * axis[b];
            len += next[a] * next[a];
        }
        if (len < 1e-12f) break;
        len = 1.f / std::sqrt(len);
        for (int a = 0; a < n; ++a) axis[a] = next[a] * len;
    }
    {
        float len = 0;
        for (int c = 0; c < n; ++c) len += axis[c] * axis[c];
        len = len > 0 ? 1.f / std::sqrt(len) : 0.f;
        for (int c = 0; c < n; ++c) axis[c] *= len;
    }
    float tmin = 1e9f, tmax = -1e9f;
    for (int i = 0; i < count; ++i) {
        float t = 0;
        for (int c = 0; c < n; ++c) t += (float(px[i][c]) - mean[c]) * axis[c];
        tmin = std::min(tmin, t);
        tmax = std::max(tmax, t);
    }
    float end[2][4];
    for (int c = 0; c < n; ++c) {
        end[0][c] = std::clamp(mean[c] + axis[c] * tmin, 0.f, 255.f);
        end[1][c] = std::clamp(mean[c] + axis[c] * tmax, 0.f, 255.f);
    }
    const auto& nearest = nearestFor(f.weights);
    const auto project = [&](const float* a, const float* b, int i) {
        float t = 0, len2 = 0;
        for (int c = 0; c < n; ++c) {
            const float d = b[c] - a[c];
            t += (float(px[i][c]) - a[c]) * d;
            len2 += d * d;
        }
        return len2 > 0 ? std::clamp(t / len2, 0.f, 1.f) : 0.f;
    };
    // Least squares on the chosen weights moves both endpoints together.
    const auto refine = [&](const uint8_t* index) {
        float a00 = 0, a01 = 0, a11 = 0, b0[4]{}, b1[4]{};
        for (int i = 0; i < count; ++i) {
            const float w = float(f.weights[index[i]]) / 64.f, u = 1 - w;
            a00 += u * u; a01 += u * w; a11 += w * w;
            for (int c = 0; c < n; ++c) { b0[c] += u * float(px[i][c]); b1[c] += w * float(px[i][c]); }
        }
        const float det = a00 * a11 - a01 * a01;
        if (std::abs(det) < 1e-5f) return false;
        for (int c = 0; c < n; ++c) {
            end[0][c] = std::clamp((a11 * b0[c] - a01 * b1[c]) / det, 0.f, 255.f);
            end[1][c] = std::clamp((a00 * b1[c] - a01 * b0[c]) / det, 0.f, 255.f);
        }
        return true;
    };
    // Refine in continuous colour first; quantization and p-bits come last.
    uint8_t index[16];
    for (int round = 0; round < 2; ++round) {
        for (int i = 0; i < count; ++i) index[i] = nearest[size_t(roundUp(project(end[0], end[1], i) * 64.f))];
        if (!refine(index)) break;
    }
    Line best;
    const int combos = f.pbits == PBits::None ? 1 : f.pbits == PBits::Shared ? 2 : 4;
    const auto evaluate = [&](int combo) {
        Line line;
        line.p[0] = combo & 1;
        line.p[1] = f.pbits == PBits::Shared ? (combo & 1) : (combo >> 1 & 1);
        float e0[4], e1[4];
        for (int c = 0; c < n; ++c) {
            line.e[0][c] = quantize(end[0][c], f.bits, line.p[0], f.pbits, line.q[0][c]);
            line.e[1][c] = quantize(end[1][c], f.bits, line.p[1], f.pbits, line.q[1][c]);
            e0[c] = float(line.e[0][c]);
            e1[c] = float(line.e[1][c]);
        }
        int error = 0;
        for (int i = 0; i < count; ++i) {
            const int guess = nearest[size_t(roundUp(project(e0, e1, i) * 64.f))];
            int bestIndex = guess, bestError = INT32_MAX;
            for (int k = std::max(0, guess - 1); k <= std::min(f.levels - 1, guess + 1); ++k) {
                int e = 0;
                for (int c = 0; c < n; ++c) {
                    const int d = px[i][c] - interpolate(line.e[0][c], line.e[1][c], f.weights[k]);
                    e += d * d;
                }
                if (e < bestError) { bestError = e; bestIndex = k; }
            }
            line.index[i] = uint8_t(bestIndex);
            error += bestError;
        }
        line.error = error;
        if (error < best.error) best = line;
    };
    for (int combo = 0; combo < combos; ++combo) evaluate(combo);
    // One more pass from the quantized indices, keeping the better result.
    if (best.error > 0 && refine(best.index)) {
        const int combo = best.p[0] | (f.pbits == PBits::Each ? best.p[1] << 1 : 0);
        evaluate(combo);
    }
    return best;
}

void swapEnds(Line& l, int channels, int levels, const bool* members) {
    for (int c = 0; c < channels; ++c) { std::swap(l.q[0][c], l.q[1][c]); std::swap(l.e[0][c], l.e[1][c]); }
    std::swap(l.p[0], l.p[1]);
    for (int i = 0; i < 16; ++i)
        if (!members || members[i]) l.index[i] = uint8_t(levels - 1 - l.index[i]);
}

struct Packed {
    std::array<uint8_t, 16> bytes;
    int error; // Exact: fitted with the decoder's own arithmetic.
};
Packed packMode6(const Block& rgba) {
    int px[16][4];
    for (int i = 0; i < 16; ++i)
        for (int c = 0; c < 4; ++c) px[i][c] = rgba[size_t(4 * i + c)];
    auto line = fitLine(px, 16, Mode6Format);
    if (line.index[0] & 8) swapEnds(line, 4, 16, nullptr);
    BitWriter w;
    w.put(1u << 6, 7);
    for (int c = 0; c < 4; ++c)
        for (int k = 0; k < 2; ++k) w.put(uint32_t(line.q[k][c]), 7);
    w.put(uint32_t(line.p[0]), 1);
    w.put(uint32_t(line.p[1]), 1);
    for (int i = 0; i < 16; ++i) w.put(line.index[i], i == 0 ? 3 : 4);
    return {w.bytes(), line.error};
}

// Modes 1 and 3: two subsets. Mode 1 has 6-bit endpoints with a p-bit per
// subset and 3-bit indices; mode 3 has 7-bit endpoints with a p-bit each and
// 2-bit indices, for flat colours meeting at a sharp edge.
Packed packTwoSubsets(const Block& rgba, int partition, bool three) {
    const Format& f = three ? Mode3Format : Mode1Format;
    const int top = f.levels - 1, half = f.levels / 2, indexBits = three ? 2 : 3;
    Line lines[2];
    int members[2][16], counts[2]{};
    for (int i = 0; i < 16; ++i) {
        const int s = subsetOf(partition, i);
        members[s][counts[s]++] = i;
    }
    uint8_t index[16]{};
    for (int s = 0; s < 2; ++s) {
        int px[16][4];
        for (int k = 0; k < counts[s]; ++k)
            for (int c = 0; c < 3; ++c) px[k][c] = rgba[size_t(4 * members[s][k] + c)];
        lines[s] = fitLine(px, counts[s], f);
        for (int k = 0; k < counts[s]; ++k) index[members[s][k]] = lines[s].index[k];
    }
    const int anchors[2]{0, Anchor2[partition]};
    for (int s = 0; s < 2; ++s) {
        if (index[anchors[s]] < half) continue;
        for (int c = 0; c < 3; ++c) std::swap(lines[s].q[0][c], lines[s].q[1][c]);
        std::swap(lines[s].p[0], lines[s].p[1]);
        for (int i = 0; i < 16; ++i)
            if (subsetOf(partition, i) == s) index[i] = uint8_t(top - index[i]);
    }
    BitWriter w;
    if (three) w.put(1u << 3, 4);
    else w.put(2, 2);
    w.put(uint32_t(partition), 6);
    for (int c = 0; c < 3; ++c)
        for (int s = 0; s < 2; ++s)
            for (int k = 0; k < 2; ++k) w.put(uint32_t(lines[s].q[k][c]), f.bits);
    if (three) {
        for (int s = 0; s < 2; ++s)
            for (int k = 0; k < 2; ++k) w.put(uint32_t(lines[s].p[k]), 1);
    } else {
        w.put(uint32_t(lines[0].p[0]), 1);
        w.put(uint32_t(lines[1].p[0]), 1);
    }
    for (int i = 0; i < 16; ++i) w.put(index[i], i == anchors[0] || i == anchors[1] ? indexBits - 1 : indexBits);
    return {w.bytes(), lines[0].error + lines[1].error};
}

Packed packMode5(const Block& rgba, int rotation) {
    int color[16][4], alpha[16][4];
    for (int i = 0; i < 16; ++i) {
        int v[4];
        for (int c = 0; c < 4; ++c) v[c] = rgba[size_t(4 * i + c)];
        if (rotation) std::swap(v[3], v[rotation - 1]);
        for (int c = 0; c < 3; ++c) color[i][c] = v[c];
        alpha[i][0] = v[3];
    }
    auto c = fitLine(color, 16, Mode5Color);
    auto a = fitLine(alpha, 16, Mode5Alpha);
    if (c.index[0] & 2) swapEnds(c, 3, 4, nullptr);
    if (a.index[0] & 2) swapEnds(a, 1, 4, nullptr);
    BitWriter w;
    w.put(1u << 5, 6);
    w.put(uint32_t(rotation), 2);
    for (int ch = 0; ch < 3; ++ch)
        for (int k = 0; k < 2; ++k) w.put(uint32_t(c.q[k][ch]), 7);
    for (int k = 0; k < 2; ++k) w.put(uint32_t(a.q[k][0]), 8);
    for (int i = 0; i < 16; ++i) w.put(c.index[i], i == 0 ? 1 : 2);
    for (int i = 0; i < 16; ++i) w.put(a.index[i], i == 0 ? 1 : 2);
    return {w.bytes(), c.error + a.error};
}

// Partitions ordered by how well two straight colour lines explain the block:
// the variance left after each subset's principal axis.
std::array<int, 64> rankPartitions(const Block& rgba) {
    float moments[16][9], total[9]{};
    for (int i = 0; i < 16; ++i) {
        const float r = rgba[size_t(4 * i)], g = rgba[size_t(4 * i + 1)], b = rgba[size_t(4 * i + 2)];
        const float m[9]{r, g, b, r * r, g * g, b * b, r * g, r * b, g * b};
        for (int k = 0; k < 9; ++k) { moments[i][k] = m[k]; total[k] += m[k]; }
    }
    const auto residual = [](const float* m, float count) {
        const float mr = m[0] / count, mg = m[1] / count, mb = m[2] / count;
        const float c[3][3]{{m[3] - m[0] * mr, m[6] - m[0] * mg, m[7] - m[0] * mb},
                            {m[6] - m[0] * mg, m[4] - m[1] * mg, m[8] - m[1] * mb},
                            {m[7] - m[0] * mb, m[8] - m[1] * mb, m[5] - m[2] * mb}};
        float axis[3]{1, 1, 1}, lambda = 0;
        for (int it = 0; it < 4; ++it) {
            const float x = c[0][0] * axis[0] + c[0][1] * axis[1] + c[0][2] * axis[2];
            const float y = c[1][0] * axis[0] + c[1][1] * axis[1] + c[1][2] * axis[2];
            const float z = c[2][0] * axis[0] + c[2][1] * axis[1] + c[2][2] * axis[2];
            const float len = std::sqrt(x * x + y * y + z * z);
            if (len < 1e-9f) break;
            lambda = len;
            axis[0] = x / len; axis[1] = y / len; axis[2] = z / len;
        }
        return std::max(0.f, c[0][0] + c[1][1] + c[2][2] - lambda);
    };
    std::array<float, 64> cost{};
    for (int p = 0; p < 64; ++p) {
        float zero[9]{}, one[9];
        int count = 0;
        for (int i = 0; i < 16; ++i)
            if (Partition2Text[p][i] == '0') {
                ++count;
                for (int k = 0; k < 9; ++k) zero[k] += moments[i][k];
            }
        for (int k = 0; k < 9; ++k) one[k] = total[k] - zero[k];
        cost[size_t(p)] = residual(zero, float(count)) + residual(one, float(16 - count));
    }
    std::array<int, 64> order{};
    for (int i = 0; i < 64; ++i) order[size_t(i)] = i;
    std::partial_sort(order.begin(), order.begin() + 4, order.end(),
                      [&](int a, int b) { return cost[size_t(a)] < cost[size_t(b)]; });
    return order;
}

// ---------------------------------------------------------------- BC4 / BC5

void encodeBc4(const uint8_t* values, int stride, uint8_t* out) {
    int v[16], lo = 255, hi = 0, inLo = 255, inHi = 0;
    for (int i = 0; i < 16; ++i) {
        v[i] = values[i * stride];
        lo = std::min(lo, v[i]);
        hi = std::max(hi, v[i]);
        if (v[i] > 0 && v[i] < 255) { inLo = std::min(inLo, v[i]); inHi = std::max(inHi, v[i]); }
    }
    int bestError = INT32_MAX;
    uint8_t best[8]{};
    const auto attempt = [&](int e0, int e1) {
        int pal[8]{e0, e1};
        if (e0 > e1) for (int k = 1; k < 7; ++k) pal[k + 1] = ((7 - k) * e0 + k * e1 + 3) / 7;
        else {
            for (int k = 1; k < 5; ++k) pal[k + 1] = ((5 - k) * e0 + k * e1 + 2) / 5;
            pal[6] = 0;
            pal[7] = 255;
        }
        uint64_t bits = 0;
        int error = 0;
        for (int i = 0; i < 16; ++i) {
            int bi = 0, be = INT32_MAX;
            for (int k = 0; k < 8; ++k) {
                const int d = (v[i] - pal[k]) * (v[i] - pal[k]);
                if (d < be) { be = d; bi = k; }
            }
            error += be;
            bits |= uint64_t(bi) << (3 * i);
        }
        if (error >= bestError) return;
        bestError = error;
        best[0] = uint8_t(e0);
        best[1] = uint8_t(e1);
        for (int i = 0; i < 6; ++i) best[2 + i] = uint8_t(bits >> (8 * i));
    };
    // Eight interpolated values between the extremes, searched a little around them.
    for (int a = std::max(0, hi - 2); a <= std::min(255, hi + 2); ++a)
        for (int b = std::max(0, lo - 2); b <= std::min(255, lo + 2); ++b)
            if (a > b) attempt(a, b);
    if (hi == lo) attempt(lo, lo);
    // Six values plus exact 0 and 255, for blocks that touch either end.
    if (inLo <= inHi)
        for (int a = std::max(0, inLo - 2); a <= std::min(255, inLo + 2); ++a)
            for (int b = std::max(0, inHi - 2); b <= std::min(255, inHi + 2); ++b)
                if (a <= b) attempt(a, b);
    std::memcpy(out, best, 8);
}

// ---------------------------------------------------------------- mipmaps

float srgbToLinear(uint8_t v) {
    static const auto table = [] {
        std::array<float, 256> t{};
        for (int i = 0; i < 256; ++i) {
            const float c = float(i) / 255.f;
            t[size_t(i)] = c <= .04045f ? c / 12.92f : std::pow((c + .055f) / 1.055f, 2.4f);
        }
        return t;
    }();
    return table[v];
}
uint8_t linearToSrgb(float v) {
    static const auto table = [] {
        std::array<uint8_t, 4097> t{};
        for (int i = 0; i <= 4096; ++i) {
            const float c = float(i) / 4096.f;
            const float s = c <= .0031308f ? c * 12.92f : 1.055f * std::pow(c, 1 / 2.4f) - .055f;
            t[size_t(i)] = uint8_t(std::clamp(int(std::lround(s * 255.f)), 0, 255));
        }
        return t;
    }();
    return table[size_t(std::clamp(int(std::lround(v * 4096.f)), 0, 4096))];
}

std::vector<uint8_t> halve(const std::vector<uint8_t>& src, uint32_t w, uint32_t h, TextureUse use, bool srgb) {
    const uint32_t nw = std::max(1u, w / 2), nh = std::max(1u, h / 2);
    std::vector<uint8_t> dst(size_t(nw) * nh * 4);
    for (uint32_t y = 0; y < nh; ++y)
        for (uint32_t x = 0; x < nw; ++x) {
            const uint32_t xs[2]{std::min(w - 1, 2 * x), std::min(w - 1, 2 * x + 1)};
            const uint32_t ys[2]{std::min(h - 1, 2 * y), std::min(h - 1, 2 * y + 1)};
            float sum[4]{};
            for (auto sy : ys)
                for (auto sx : xs) {
                    const auto* p = &src[(size_t(sy) * w + sx) * 4];
                    for (int c = 0; c < 4; ++c) {
                        if (use == TextureUse::Normal && c < 3) sum[c] += float(p[c]) / 127.5f - 1.f;
                        else if (srgb && c < 3) sum[c] += srgbToLinear(p[c]);
                        else sum[c] += float(p[c]);
                    }
                }
            auto* q = &dst[(size_t(y) * nw + x) * 4];
            if (use == TextureUse::Normal) {
                const float len = std::sqrt(sum[0] * sum[0] + sum[1] * sum[1] + sum[2] * sum[2]);
                for (int c = 0; c < 3; ++c) {
                    const float n = len > 1e-6f ? sum[c] / len : (c == 2 ? 1.f : 0.f);
                    q[c] = uint8_t(std::clamp(int(std::lround((n + 1.f) * 127.5f)), 0, 255));
                }
            } else {
                for (int c = 0; c < 3; ++c)
                    q[c] = srgb ? linearToSrgb(sum[c] * .25f) : uint8_t(std::lround(sum[c] * .25f));
            }
            q[3] = uint8_t(std::lround(sum[3] * .25f));
        }
    return dst;
}

Block gather(const std::vector<uint8_t>& image, uint32_t w, uint32_t h, uint32_t bx, uint32_t by) {
    Block b{};
    for (uint32_t y = 0; y < 4; ++y)
        for (uint32_t x = 0; x < 4; ++x) {
            const uint32_t sx = std::min(w - 1, bx * 4 + x), sy = std::min(h - 1, by * 4 + y);
            std::memcpy(&b[size_t(4 * (y * 4 + x))], &image[(size_t(sy) * w + sx) * 4], 4);
        }
    return b;
}

uint32_t levelSize(uint32_t size, size_t level) { return std::max(1u, size >> level); }
size_t blockBytes(uint32_t w, uint32_t h) { return size_t((w + 3) / 4) * ((h + 3) / 4) * 16; }

std::mutex cacheLock;
std::filesystem::path cacheDirectory;
CookStats totals;
thread_local bool insideParallel = false;

// Workers live for the whole run. Each call gets its own job, so a worker that
// wakes late for a finished call finds nothing left in it.
struct Job {
    const std::function<void(size_t)>* work;
    size_t count;
    std::atomic<size_t> next{0}, left;
    std::atomic<bool> stop{false};
    std::exception_ptr failure;
    std::mutex lock;
    std::condition_variable done;
    Job(const std::function<void(size_t)>* w, size_t n) : work(w), count(n), left(n) {}
};
void drain(Job& job) {
    const bool outer = insideParallel;
    insideParallel = true;
    for (size_t i; (i = job.next++) < job.count;) {
        if (!job.stop) {
            try {
                (*job.work)(i);
            } catch (...) {
                std::lock_guard l(job.lock);
                if (!job.failure) job.failure = std::current_exception();
                job.stop = true;
            }
        }
        if (--job.left == 0) {
            std::lock_guard l(job.lock);
            job.done.notify_all();
        }
    }
    insideParallel = outer;
}
class Pool {
public:
    Pool() {
        const unsigned n = std::max(1u, std::thread::hardware_concurrency()) - 1;
        for (unsigned i = 0; i < n; ++i) workers.emplace_back([this] { loop(); });
    }
    ~Pool() {
        { std::lock_guard l(lock); stopping = true; }
        wake.notify_all();
        for (auto& w : workers) w.join();
    }
    size_t size() const { return workers.size() + 1; }
    void run(size_t count, const std::function<void(size_t)>& work) {
        auto job = std::make_shared<Job>(&work, count);
        { std::lock_guard l(lock); current = job; ++generation; }
        wake.notify_all();
        drain(*job);
        std::unique_lock l(job->lock);
        job->done.wait(l, [&] { return job->left == 0; });
        if (job->failure) std::rethrow_exception(job->failure);
    }
private:
    void loop() {
        uint64_t seen = 0;
        for (;;) {
            std::shared_ptr<Job> job;
            {
                std::unique_lock l(lock);
                wake.wait(l, [&] { return stopping || generation != seen; });
                if (stopping) return;
                seen = generation;
                job = current;
            }
            drain(*job);
        }
    }
    std::vector<std::thread> workers;
    std::mutex lock;
    std::condition_variable wake;
    std::shared_ptr<Job> current;
    uint64_t generation = 0;
    bool stopping = false;
};
Pool& pool() {
    static Pool p;
    return p;
}

} // namespace

std::array<uint8_t, 16> encodeBc7(const Block& rgba, Bc7Choice force) {
    bool opaque = true;
    for (size_t i = 3; i < 64; i += 4) opaque &= rgba[i] == 255;
    if (force.mode == 6) return packMode6(rgba).bytes;
    if (force.mode == 1 || force.mode == 3) return packTwoSubsets(rgba, std::max(0, force.partition), force.mode == 3).bytes;
    if (force.mode == 5) return packMode5(rgba, std::max(0, force.rotation)).bytes;
    if (force.mode >= 0) throw std::invalid_argument("bEngine encodes BC7 modes 1, 3, 5 and 6");
    auto first = packMode6(rgba);
    auto best = first.bytes;
    int bestError = first.error;
    // A block that mode 6 already reproduces to about one level per channel stays.
    constexpr int Good = 24;
    if (bestError <= Good) return best;
    const auto consider = [&](const Packed& candidate) {
        if (candidate.error < bestError) { bestError = candidate.error; best = candidate.bytes; }
    };
    if (opaque) {
        const auto order = rankPartitions(rgba);
        for (int k = 0; k < 3; ++k) consider(packTwoSubsets(rgba, order[size_t(k)], false));
        for (int k = 0; k < 2 && bestError > Good; ++k) consider(packTwoSubsets(rgba, order[size_t(k)], true));
    } else {
        for (int r = 0; r < 4 && bestError > Good; ++r) consider(packMode5(rgba, r));
    }
    return best;
}

std::array<uint8_t, 16> encodeBc5(const Block& rgba) {
    std::array<uint8_t, 16> out{};
    encodeBc4(&rgba[0], 4, &out[0]);
    encodeBc4(&rgba[1], 4, &out[8]);
    return out;
}

Block decodeBlock(TextureFormat format, std::span<const uint8_t, 16> block) {
    if (format == TextureFormat::BC7) return decodeBc7(block);
    if (format != TextureFormat::BC5) throw std::invalid_argument("Not a block format");
    Block out{};
    decodeBc4(block.data(), &out[0], 4);
    decodeBc4(block.data() + 8, &out[1], 4);
    for (size_t i = 0; i < 16; ++i) { out[4 * i + 2] = 0; out[4 * i + 3] = 255; }
    return out;
}

void parallelFor(size_t count, const std::function<void(size_t)>& work) {
    // Nested calls and single items run here; the workers are already busy.
    if (insideParallel || count <= 1) {
        for (size_t i = 0; i < count; ++i) work(i);
        return;
    }
    pool().run(count, work);
}

float cookTexture(Texture& t, TextureUse use) {
    if (!t.width || !t.height || t.rgba.size() != size_t(t.width) * t.height * 4)
        throw std::invalid_argument("Cooking expects an RGBA8 texture");
    t.cooked = 0;
    t.format = use == TextureUse::Normal ? TextureFormat::BC5 : TextureFormat::BC7;
    const bool srgb = t.srgb && use == TextureUse::Color;
    const size_t count = size_t(std::bit_width(std::max(t.width, t.height)));
    t.levels.assign(count, {});
    std::vector<uint8_t> image = std::move(t.rgba);
    t.rgba.clear();
    t.rgba.shrink_to_fit();
    double error = 0;
    for (size_t level = 0; level < count; ++level) {
        const uint32_t w = levelSize(t.width, level), h = levelSize(t.height, level);
        const uint32_t bw = (w + 3) / 4, bh = (h + 3) / 4;
        auto& out = t.levels[level];
        out.resize(size_t(bw) * bh * 16);
        std::vector<double> rows(bh);
        parallelFor(bh, [&](size_t by) {
            double rowError = 0;
            for (uint32_t bx = 0; bx < bw; ++bx) {
                const auto block = gather(image, w, h, bx, uint32_t(by));
                const auto bytes = t.format == TextureFormat::BC5 ? encodeBc5(block) : encodeBc7(block);
                std::memcpy(&out[(size_t(by) * bw + bx) * 16], bytes.data(), 16);
                if (level == 0) {
                    const auto back = decodeBlock(t.format, bytes);
                    for (uint32_t y = 0; y < 4; ++y)
                        for (uint32_t x = 0; x < 4; ++x) {
                            if (bx * 4 + x >= w || by * 4 + y >= h) continue;
                            const size_t k = 4 * (y * 4 + x);
                            for (int c = 0; c < (t.format == TextureFormat::BC5 ? 2 : 4); ++c) {
                                const double d = double(back[k + size_t(c)]) - double(block[k + size_t(c)]);
                                rowError += d * d;
                            }
                        }
                }
            }
            rows[by] = rowError;
        });
        if (level == 0)
            for (double r : rows) error += r;
        if (level + 1 < count) image = halve(image, w, h, use, srgb);
    }
    const double channels = t.format == TextureFormat::BC5 ? 2 : 4;
    const double mse = error / (double(t.width) * t.height * channels);
    return mse <= 1e-10 ? 99.f : float(10 * std::log10(255.0 * 255.0 / mse));
}

namespace {
void requirePixels(const Texture& t) {
    if (t.released()) throw std::logic_error("Texture " + t.name + " was released: restore it before reading its pixels");
}
} // namespace

std::vector<uint8_t> texturePixels(const Texture& t, size_t level) {
    requirePixels(t);
    if (t.format == TextureFormat::RGBA8) {
        if (level) throw std::invalid_argument("RGBA8 textures keep only level 0 on the CPU");
        return t.rgba;
    }
    if (level >= t.levels.size()) throw std::out_of_range("Texture level");
    const uint32_t w = levelSize(t.width, level), h = levelSize(t.height, level), bw = (w + 3) / 4;
    std::vector<uint8_t> out(size_t(w) * h * 4);
    const auto& data = t.levels[level];
    if (data.size() != blockBytes(w, h)) throw std::invalid_argument("Cooked level has the wrong size");
    for (uint32_t by = 0; by < (h + 3) / 4; ++by)
        for (uint32_t bx = 0; bx < bw; ++bx) {
            const auto block = decodeBlock(t.format, std::span<const uint8_t, 16>(&data[(size_t(by) * bw + bx) * 16], 16));
            for (uint32_t y = 0; y < 4; ++y)
                for (uint32_t x = 0; x < 4; ++x)
                    if (bx * 4 + x < w && by * 4 + y < h)
                        std::memcpy(&out[(size_t(by * 4 + y) * w + bx * 4 + x) * 4], &block[4 * (y * 4 + x)], 4);
        }
    return out;
}

glm::u8vec4 texel(const Texture& t, uint32_t x, uint32_t y) {
    requirePixels(t);
    if (x >= t.width || y >= t.height) throw std::out_of_range("Texel outside texture");
    if (t.format == TextureFormat::RGBA8) {
        const auto* p = &t.rgba.at((size_t(y) * t.width + x) * 4);
        return {p[0], p[1], p[2], p[3]};
    }
    const uint32_t bw = (t.width + 3) / 4;
    const auto& data = t.levels.at(0);
    const auto block = decodeBlock(t.format, std::span<const uint8_t, 16>(&data.at((size_t(y / 4) * bw + x / 4) * 16), 16));
    const auto* p = &block[4 * ((y % 4) * 4 + x % 4)];
    return {p[0], p[1], p[2], p[3]};
}

size_t textureBytes(const Texture& t) {
    size_t total = t.rgba.size();
    for (const auto& l : t.levels) total += l.size();
    return total;
}

void setTextureCache(const std::filesystem::path& directory) {
    std::lock_guard lock(cacheLock);
    cacheDirectory = directory;
    if (!directory.empty()) {
        std::error_code ignored;
        std::filesystem::create_directories(directory, ignored);
    }
}
std::filesystem::path textureCache() {
    std::lock_guard lock(cacheLock);
    return cacheDirectory;
}

CookStats cookStats() {
    std::lock_guard lock(cacheLock);
    return totals;
}
void resetCookStats() {
    std::lock_guard lock(cacheLock);
    totals = {};
}
void noteCooked(bool fromCache, double seconds, float psnr) {
    std::lock_guard lock(cacheLock);
    if (fromCache) { ++totals.cached; return; }
    ++totals.cooked;
    totals.cookSeconds += seconds;
    totals.worstPsnr = std::min(totals.worstPsnr, psnr);
}

uint64_t hashBytes(std::span<const uint8_t> bytes, uint64_t seed) {
    uint64_t h = seed ^ 0x9E3779B97F4A7C15ull ^ (uint64_t(bytes.size()) * 0xC2B2AE3D27D4EB4Full);
    const auto mix = [&](uint64_t w) {
        h ^= w * 0x87C37B91114253D5ull;
        h = std::rotl(h, 31) * 0x4CF5AD432745937Full;
    };
    size_t i = 0;
    for (; i + 8 <= bytes.size(); i += 8) {
        uint64_t w;
        std::memcpy(&w, bytes.data() + i, 8);
        mix(w);
    }
    uint64_t tail = 0;
    for (size_t k = 0; i < bytes.size(); ++i, ++k) tail |= uint64_t(bytes[i]) << (8 * k);
    mix(tail);
    h ^= h >> 33;
    h *= 0xFF51AFD7ED558CCDull;
    h ^= h >> 33;
    return h;
}

namespace {
struct Header {
    char magic[4];
    uint32_t version, width, height;
    uint8_t format, srgb;
    uint16_t levels;
};
std::filesystem::path entry(uint64_t key) {
    char name[32];
    std::snprintf(name, sizeof(name), "%016llx.btex", static_cast<unsigned long long>(key));
    return textureCache() / name;
}
// Whether the cache has an entry for this texture, whole by its header and size.
bool stored(uint64_t key, const Texture& t) {
    if (textureCache().empty()) return false;
    std::error_code failed;
    const auto bytes = std::filesystem::file_size(entry(key), failed);
    if (failed || bytes != sizeof(Header) + textureBytes(t)) return false;
    std::ifstream in(entry(key), std::ios::binary);
    Header h{};
    return in.read(reinterpret_cast<char*>(&h), sizeof(h)) && !std::memcmp(h.magic, "BTEX", 4) && h.version == CookVersion &&
           h.width == t.width && h.height == t.height && h.format == uint8_t(t.format) && h.levels == t.levels.size();
}
} // namespace

std::optional<Texture> loadCooked(uint64_t key) {
    const auto dir = textureCache();
    if (dir.empty()) return std::nullopt;
    std::ifstream in(entry(key), std::ios::binary);
    if (!in) return std::nullopt;
    Header h{};
    if (!in.read(reinterpret_cast<char*>(&h), sizeof(h)) || std::memcmp(h.magic, "BTEX", 4) || h.version != CookVersion ||
        !h.width || !h.height || h.width > 16384 || h.height > 16384 ||
        (h.format != uint8_t(TextureFormat::BC7) && h.format != uint8_t(TextureFormat::BC5)) ||
        h.levels != std::bit_width(std::max(h.width, h.height)))
        return std::nullopt;
    Texture t;
    t.width = h.width;
    t.height = h.height;
    t.srgb = h.srgb != 0;
    t.format = TextureFormat(h.format);
    t.levels.resize(h.levels);
    for (size_t l = 0; l < h.levels; ++l) {
        auto& data = t.levels[l];
        data.resize(blockBytes(levelSize(h.width, l), levelSize(h.height, l)));
        if (!in.read(reinterpret_cast<char*>(data.data()), std::streamsize(data.size()))) return std::nullopt;
    }
    return t;
}

bool storeCooked(uint64_t key, const Texture& t) {
    if (textureCache().empty() || t.format == TextureFormat::RGBA8) return false;
    const auto target = entry(key);
    auto temporary = target;
    temporary += ".tmp" + std::to_string(std::hash<std::thread::id>{}(std::this_thread::get_id()));
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        Header h{{'B', 'T', 'E', 'X'}, CookVersion, t.width, t.height, uint8_t(t.format), uint8_t(t.srgb), uint16_t(t.levels.size())};
        out.write(reinterpret_cast<const char*>(&h), sizeof(h));
        for (const auto& l : t.levels) out.write(reinterpret_cast<const char*>(l.data()), std::streamsize(l.size()));
        out.flush();
        if (!out) {
            out.close();
            std::error_code ignored;
            std::filesystem::remove(temporary, ignored);
            return false;
        }
    }
    std::error_code failed;
    std::filesystem::rename(temporary, target, failed);
    if (failed) std::filesystem::remove(temporary, failed);
    return stored(key, t); // Another load may have written it first.
}

size_t releaseTexture(Texture& t) {
    if (!t.cooked || t.format == TextureFormat::RGBA8 || t.levels.empty() || !stored(t.cooked, t)) return 0;
    const size_t bytes = textureBytes(t);
    t.levels.clear();
    t.levels.shrink_to_fit();
    return bytes;
}

size_t releaseTextures(Mesh& mesh) {
    size_t bytes = 0;
    for (auto& t : mesh.textures) bytes += releaseTexture(t);
    return bytes;
}

void restoreTextures(Mesh& mesh) {
    std::vector<size_t> gone;
    for (size_t i = 0; i < mesh.textures.size(); ++i)
        if (mesh.textures[i].released()) gone.push_back(i);
    if (gone.empty()) return;
    std::vector<std::vector<std::vector<uint8_t>>> levels(gone.size());
    parallelFor(gone.size(), [&](size_t k) {
        const auto& t = mesh.textures[gone[k]];
        auto back = loadCooked(t.cooked);
        if (back && back->width == t.width && back->height == t.height && back->format == t.format) levels[k] = std::move(back->levels);
    });
    std::string lost;
    size_t missing = 0;
    for (size_t k = 0; k < gone.size(); ++k) {
        if (!levels[k].empty() || ++missing > 8) continue; // The whole cache may be gone.
        const auto& t = mesh.textures[gone[k]];
        lost += (lost.empty() ? "" : ", ") + (t.name.empty() ? std::string("unnamed") : t.name) + " (" + std::to_string(t.width) + "x" +
                std::to_string(t.height) + ", " + entry(t.cooked).filename().string() + ")";
    }
    if (missing > 8) lost += " and " + std::to_string(missing - 8) + " more";
    if (missing) throw std::runtime_error("The texture cache no longer has " + lost);
    for (size_t k = 0; k < gone.size(); ++k) mesh.textures[gone[k]].levels = std::move(levels[k]);
}

bool sameTexture(const Texture& a, const Texture& b) {
    if (a.srgb != b.srgb || a.width != b.width || a.height != b.height || a.nearest != b.nearest || a.u != b.u || a.v != b.v ||
        a.format != b.format)
        return false;
    if (a.cooked && a.cooked == b.cooked) return true;
    return !a.released() && !b.released() && a.rgba == b.rgba && a.levels == b.levels;
}

} // namespace be
