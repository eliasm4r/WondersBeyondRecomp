#include "movie_filter.h"

#include <algorithm>
#include <cstdint>
#include <cstring>

#include "wp/memory.h"

namespace wp::game {

namespace {

// Compiler vectors rather than NEON intrinsics, so the same code is tested on a PC. Pixels are widened to 16 bits.
using Bytes = uint8_t __attribute__((vector_size(16)));
using HalfBytes = uint8_t __attribute__((vector_size(8)));
using Lanes = int16_t __attribute__((vector_size(16)));
using Pairs = uint16_t __attribute__((vector_size(16)));

constexpr uint32_t kLanes = 8;
constexpr uint32_t kTile = 8;
constexpr uint32_t kTileBytes = 32;
constexpr uint32_t kRows = 4;
constexpr uint32_t kWindow = kLanes * kTile;
constexpr uint32_t kWidest = 1024;
constexpr uint32_t kHighestThreshold = 1023;
constexpr int kReach = 32;
constexpr uint32_t kClampTable = 0xffffc880;

struct Edge {
    Lanes p2, p1, p0, q0, q1, q2;
};

template <typename V, typename T>
V load(const T* from) {
    V value;
    std::memcpy(&value, from, sizeof value);
    return value;
}

template <typename V, typename T>
void store(T* to, V value) {
    std::memcpy(to, &value, sizeof value);
}

Lanes distance(Lanes a, Lanes b) {
    Lanes d = a - b;
    return d < 0 ? -d : d;
}

Lanes clamped(Lanes v) {
    v = v < 0 ? Lanes{} : v;
    return v > 255 ? Lanes{} + 255 : v;
}

// Smooths the step between p0 and q0 where the picture is otherwise flat; luma also moves the next pixel on each side.
void smooth(Edge& e, Lanes where, int16_t step, int16_t flat, bool luma) {
    where &= (distance(e.p0, e.q0) < step) & (distance(e.p1, e.p0) < flat) & (distance(e.q1, e.q0) < flat);
    Lanes middle = (e.p0 + e.q0 + 1) >> 1;
    Lanes slope = (e.p1 - e.q1 + 4) >> 3;
    if (luma) {
        Lanes p = where & (distance(e.p2, e.p0) < flat);
        Lanes q = where & (distance(e.q2, e.q0) < flat);
        e.p1 = p ? (e.p2 + middle + 1) >> 1 : e.p1;
        e.q1 = q ? (e.q2 + middle + 1) >> 1 : e.q1;
    }
    e.p0 = where ? clamped(middle + slope) : e.p0;
    e.q0 = where ? clamped(middle - slope) : e.q0;
}

Bytes evens(Bytes a, Bytes b) {
    return __builtin_shuffle(a, b, Bytes{0, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28, 30});
}

Bytes odds(Bytes a, Bytes b) {
    return __builtin_shuffle(a, b, Bytes{1, 3, 5, 7, 9, 11, 13, 15, 17, 19, 21, 23, 25, 27, 29, 31});
}

Bytes low_mix(Bytes a, Bytes b) {
    return __builtin_shuffle(a, b, Bytes{0, 16, 1, 17, 2, 18, 3, 19, 4, 20, 5, 21, 6, 22, 7, 23});
}

Bytes high_mix(Bytes a, Bytes b) {
    return __builtin_shuffle(a, b, Bytes{8, 24, 9, 25, 10, 26, 11, 27, 12, 28, 13, 29, 14, 30, 15, 31});
}

Lanes first_of(Bytes pairs) {
    return reinterpret_cast<Lanes>(reinterpret_cast<Pairs>(pairs) & 0xff);
}

Lanes second_of(Bytes pairs) {
    return reinterpret_cast<Lanes>(reinterpret_cast<Pairs>(pairs) >> 8);
}

Bytes paired(Lanes first, Lanes second) {
    return reinterpret_cast<Bytes>(first | (second << 8));
}

// Smooths up to eight tile borders of one line of pixels. The 64 bytes start at the fourth-last pixel before the first
// border, so pixel n of every group of eight is p3 p2 p1 p0 q0 q1 q2 q3.
void smooth_line(uint8_t* pixels, uint32_t borders, int16_t step, int16_t flat, bool luma) {
    Bytes v0 = load<Bytes>(pixels), v1 = load<Bytes>(pixels + 16), v2 = load<Bytes>(pixels + 32), v3 = load<Bytes>(pixels + 48);
    Bytes even0 = evens(v0, v1), even1 = evens(v2, v3), odd0 = odds(v0, v1), odd1 = odds(v2, v3);
    Bytes p3q0 = evens(even0, even1), p1q2 = odds(even0, even1), p2q1 = evens(odd0, odd1), p0q3 = odds(odd0, odd1);
    Edge e{first_of(p2q1), first_of(p1q2), first_of(p0q3), second_of(p3q0), second_of(p2q1), second_of(p1q2)};
    Lanes q3 = second_of(p0q3);
    Lanes index = {0, 1, 2, 3, 4, 5, 6, 7};
    smooth(e, index < static_cast<int16_t>(borders), step, flat, luma);
    p3q0 = paired(first_of(p3q0), e.q0);
    p2q1 = paired(e.p2, e.q1);
    p1q2 = paired(e.p1, e.q2);
    p0q3 = paired(e.p0, q3);
    even0 = low_mix(p3q0, p1q2);
    even1 = high_mix(p3q0, p1q2);
    odd0 = low_mix(p2q1, p0q3);
    odd1 = high_mix(p2q1, p0q3);
    store(pixels, low_mix(even0, odd0));
    store(pixels + 16, high_mix(even0, odd0));
    store(pixels + 32, low_mix(even1, odd1));
    store(pixels + 48, high_mix(even1, odd1));
}

Lanes widened(const uint8_t* pixels) {
    return __builtin_convertvector(load<HalfBytes>(pixels), Lanes);
}

void narrowed(uint8_t* pixels, Lanes value) {
    store(pixels, __builtin_convertvector(value, HalfBytes));
}

// The game limits pixels to 0..255 through a table; make sure it is the plain one.
bool plain_clamp(const Cpu& c) {
    static uint32_t checked = 0;
    uint32_t table = rd32(c.r[13] + kClampTable);
    if (table != checked) {
        for (int i = -kReach; i < 256 + kReach; i++) {
            if (rd8(table + static_cast<uint32_t>(i)) != std::clamp(i, 0, 255)) {
                return false;
            }
        }
        checked = table;
    }
    return true;
}

bool usual(const Cpu& c) {
    return c.r[5] >= kTile && c.r[5] <= kWidest && c.r[5] % kTile == 0 && c.r[6] <= kHighestThreshold && c.r[7] <= kHighestThreshold && plain_clamp(c);
}

// r3 texture tiles, r4 pixel lines, r5 their width, r6 and r7 the filter's thresholds: copies four lines into a row of
// 8x4 tiles, smoothing the borders between them.
bool movie_row(Cpu& c, bool luma) {
    if (!usual(c)) {
        return false;
    }
    uint32_t width = c.r[5];
    uint32_t tiles = width / kTile;
    uint8_t* output = host(c.r[3]);
    const uint8_t* input = host(c.r[4]);
    alignas(16) uint8_t line[kWidest + kWindow];
    for (uint32_t row = 0; row < kRows; row++) {
        std::memcpy(line, input + row * width, width);
        std::memset(line + width, 0, kWindow);
        for (uint32_t border = 0; border + 1 < tiles; border += kLanes) {
            smooth_line(line + border * kTile + kTile / 2, tiles - 1 - border, static_cast<int16_t>(c.r[6]), static_cast<int16_t>(c.r[7]), luma);
        }
        for (uint32_t tile = 0; tile < tiles; tile++) {
            std::memcpy(output + tile * kTileBytes + row * kTile, line + tile * kTile, kTile);
        }
    }
    return true;
}

}

bool movie_luma_row(Cpu& c) {
    return movie_row(c, true);
}

bool movie_chroma_row(Cpu& c) {
    return movie_row(c, false);
}

// r3 and r4 two rows of tiles, one above the other, r5 their width, r6 and r7 the thresholds: smooths the border between.
bool movie_row_edge(Cpu& c) {
    if (!usual(c)) {
        return false;
    }
    uint8_t* above = host(c.r[3]);
    uint8_t* below = host(c.r[4]);
    for (uint32_t tile = 0; tile < c.r[5] / kTile; tile++, above += kTileBytes, below += kTileBytes) {
        Edge e{widened(above + 8), widened(above + 16), widened(above + 24), widened(below), widened(below + 8), widened(below + 16)};
        smooth(e, ~Lanes{}, static_cast<int16_t>(c.r[6]), static_cast<int16_t>(c.r[7]), true);
        narrowed(above + 16, e.p1);
        narrowed(above + 24, e.p0);
        narrowed(below, e.q0);
        narrowed(below + 8, e.q1);
    }
    return true;
}

}
