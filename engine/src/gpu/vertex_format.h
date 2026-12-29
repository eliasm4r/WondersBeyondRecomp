#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

// How the game describes the vertices of a draw, and what the values in them mean.

namespace wp::gx {

constexpr uint32_t kTexCoordCount = 8;
constexpr size_t kArrayReadMargin = 256; // At least this much memory follows whatever is read from a vertex array.

enum Attribute : uint32_t { kNone = 0, kDirect = 1, kIndex8 = 2, kIndex16 = 3 };

/// Where one value of a vertex comes from and how it is stored.
struct Element {
    uint32_t mode = kNone;
    uint32_t components = 0;
    uint32_t format = 0;
    uint32_t shift = 0;
    uint32_t direct_size = 0;
};

struct Layout {
    bool position_matrix = false;
    uint32_t texture_matrices = 0;
    Element position;
    Element normal;
    Element color[2];
    Element texture[kTexCoordCount];
    uint32_t size = 0;
};

inline uint32_t be32(const uint8_t* data) {
    return (static_cast<uint32_t>(data[0]) << 24) | (static_cast<uint32_t>(data[1]) << 16) |
           (static_cast<uint32_t>(data[2]) << 8) | data[3];
}

inline uint32_t be16(const uint8_t* data) {
    return (static_cast<uint32_t>(data[0]) << 8) | data[1];
}

inline float bits_to_float(uint32_t bits) {
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

inline uint32_t component_size(uint32_t format) {
    switch (format) {
    case 0:
    case 1:
        return 1;
    case 2:
    case 3:
        return 2;
    default:
        return 4;
    }
}

inline uint32_t color_size(uint32_t format) {
    static const uint32_t kSizes[] = {2, 3, 4, 2, 3, 4, 4, 4};
    return kSizes[format & 7];
}

inline uint32_t element_size(const Element& element) {
    switch (element.mode) {
    case kDirect:
        return element.direct_size;
    case kIndex8:
        return 1;
    case kIndex16:
        return 2;
    default:
        return 0;
    }
}

inline const std::array<float, 32> kShiftScale = [] {
    std::array<float, 32> scale{};
    for (int i = 0; i < 32; i++) {
        scale[i] = std::ldexp(1.0f, -i);
    }
    return scale;
}();

inline float read_number(const uint8_t* p, uint32_t format, uint32_t shift) {
    float value;
    switch (format) {
    case 0:
        value = static_cast<float>(p[0]);
        break;
    case 1:
        value = static_cast<float>(static_cast<int8_t>(p[0]));
        break;
    case 2:
        value = static_cast<float>(be16(p));
        break;
    case 3:
        value = static_cast<float>(static_cast<int16_t>(be16(p)));
        break;
    default:
        return bits_to_float(be32(p));
    }
    return value * kShiftScale[shift];
}

inline float read_normal_component(const uint8_t* p, uint32_t format) {
    switch (format) {
    case 0:
        return static_cast<float>(p[0]) * kShiftScale[7];
    case 1:
        return static_cast<float>(static_cast<int8_t>(p[0])) * kShiftScale[6];
    case 2:
        return static_cast<float>(be16(p)) * kShiftScale[15];
    case 3:
        return static_cast<float>(static_cast<int16_t>(be16(p))) * kShiftScale[14];
    default:
        return bits_to_float(be32(p));
    }
}

inline uint8_t color_byte(float value) {
    return static_cast<uint8_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f);
}

template <int Bits>
inline const std::array<uint8_t, 1 << Bits> kExpand = [] {
    std::array<uint8_t, 1 << Bits> table{};
    for (int i = 0; i < (1 << Bits); i++) {
        table[i] = color_byte(i / static_cast<float>((1 << Bits) - 1));
    }
    return table;
}();

inline void read_color(const uint8_t* p, uint32_t format, uint8_t* out) {
    switch (format) {
    case 0: {
        uint32_t v = be16(p);
        out[0] = kExpand<5>[(v >> 11) & 31];
        out[1] = kExpand<6>[(v >> 5) & 63];
        out[2] = kExpand<5>[v & 31];
        out[3] = 255;
        break;
    }
    case 1:
    case 2:
        out[0] = p[0];
        out[1] = p[1];
        out[2] = p[2];
        out[3] = 255;
        break;
    case 3: {
        uint32_t v = be16(p);
        out[0] = kExpand<4>[(v >> 12) & 15];
        out[1] = kExpand<4>[(v >> 8) & 15];
        out[2] = kExpand<4>[(v >> 4) & 15];
        out[3] = kExpand<4>[v & 15];
        break;
    }
    case 4: {
        uint32_t v = (static_cast<uint32_t>(p[0]) << 16) | (static_cast<uint32_t>(p[1]) << 8) | p[2];
        out[0] = kExpand<6>[(v >> 18) & 63];
        out[1] = kExpand<6>[(v >> 12) & 63];
        out[2] = kExpand<6>[(v >> 6) & 63];
        out[3] = kExpand<6>[v & 63];
        break;
    }
    default:
        std::memcpy(out, p, 4);
        break;
    }
}

}
