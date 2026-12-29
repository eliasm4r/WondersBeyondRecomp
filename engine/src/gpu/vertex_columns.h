#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

#if defined(__aarch64__)
#include <arm_neon.h>
#endif

#include "vertex_format.h"
#include "wp/memory.h"

// Unpacks the vertices of a draw one value after the other: all positions, then all normals and so on. Where a value comes
// from and how it is stored is the same for every vertex, so that is decided once and the loops do nothing but convert.

namespace wp::gx {

struct VertexArray {
    uint32_t address;
    size_t stride;
    const uint8_t* base;
};

/// What a finished vertex consists of: position, two colors, then as wanted the normal, twelve bytes that say which matrices
/// it uses, and texture coordinates.
struct VertexWants {
    uint32_t stride = 0;
    uint32_t inputs = 0; // Texture coordinates.
    bool normal = false;
    bool indices = false;
    uint32_t from_vertex[2] = {}; // The bits of a color that come from the vertex, if it has one. The others are `material`.
    uint8_t material[2][4] = {};
    uint32_t position_matrix = 0; // For vertices that do not name one.
    uint32_t texture_matrix[kTexCoordCount] = {};
};

struct VertexColumn {
    using Unpack = void (*)(const VertexColumn& column, const uint8_t* stream, uint8_t* out, uint32_t count);
    Unpack unpack = nullptr;
    uint32_t in = 0;     // Place in a vertex of the display list
    uint32_t size = 0;   // and that vertex's size,
    uint32_t out = 0;    // the same for the finished one.
    uint32_t stride = 0;
    const uint8_t* base = nullptr;
    size_t step = 0;
    float scale = 1.0f;
    uint32_t mask = 0;
    uint8_t fixed[12] = {};
};

struct VertexPlan {
    static constexpr uint32_t kMost = 5 + kTexCoordCount;
    VertexColumn columns[kMost];
    uint32_t count = 0;
};

namespace columns {

template <uint32_t Mode>
inline const uint8_t* place(const uint8_t* stream, const uint8_t* base, size_t step) {
    if constexpr (Mode == kDirect) {
        return stream;
    } else if constexpr (Mode == kIndex8) {
        return base + stream[0] * step;
    } else {
        uint16_t index;
        std::memcpy(&index, stream, sizeof index);
        return base + __builtin_bswap16(index) * step;
    }
}

template <uint32_t Format>
inline float number(const uint8_t* p, float scale) {
    if constexpr (Format == 0) {
        return static_cast<float>(p[0]) * scale;
    } else if constexpr (Format == 1) {
        return static_cast<float>(static_cast<int8_t>(p[0])) * scale;
    } else {
        uint16_t half;
        std::memcpy(&half, p, sizeof half);
        half = __builtin_bswap16(half);
        return static_cast<float>(Format == 2 ? static_cast<int32_t>(half) : static_cast<int32_t>(static_cast<int16_t>(half))) * scale;
    }
}

/// `Given` numbers of one format, followed by zeros up to `Wanted`.
template <uint32_t Mode, uint32_t Format, uint32_t Given, uint32_t Wanted>
void numbers(const VertexColumn& column, const uint8_t* stream, uint8_t* out, uint32_t count) {
    static_assert(Given <= Wanted && Wanted <= 3);
    const uint32_t size = column.size;
    const uint32_t stride = column.stride;
    const uint8_t* const base = column.base;
    const size_t step = column.step;
    const float scale = column.scale;
    stream += column.in;
    out += column.out;
    for (; count != 0; count--, stream += size, out += stride) {
        const uint8_t* p = place<Mode>(stream, base, step);
#if defined(__aarch64__)
        // Memory goes on behind an array, but not behind the display list.
        if constexpr (Mode != kDirect && Given >= 2) {
            float32x4_t values;
            if constexpr (Format >= 4) {
                values = vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(p)));
            } else {
                uint8x8_t bytes = vld1_u8(p);
                if constexpr (Format == 0) {
                    bytes = vreinterpret_u8_u16(vget_low_u16(vmovl_u8(bytes)));
                } else if constexpr (Format == 1) {
                    bytes = vreinterpret_u8_s16(vget_low_s16(vmovl_s8(vreinterpret_s8_u8(bytes))));
                } else {
                    bytes = vrev16_u8(bytes);
                }
                if constexpr (Format % 2 == 0) {
                    values = vcvtq_f32_u32(vmovl_u16(vreinterpret_u16_u8(bytes)));
                } else {
                    values = vcvtq_f32_s32(vmovl_s16(vreinterpret_s16_u8(bytes)));
                }
                values = vmulq_n_f32(values, scale);
            }
            vst1_u8(out, vreinterpret_u8_f32(vget_low_f32(values)));
            if constexpr (Wanted == 3) {
                const float third = Given == 3 ? vgetq_lane_f32(values, 2) : 0.0f;
                std::memcpy(out + 8, &third, sizeof third);
            }
            continue;
        }
#endif
        if constexpr (Format >= 4) {
            uint32_t words[Wanted] = {};
            std::memcpy(words, p, Given * sizeof words[0]);
            for (uint32_t i = 0; i < Given; i++) {
                words[i] = __builtin_bswap32(words[i]);
            }
            std::memcpy(out, words, sizeof words);
        } else {
            constexpr uint32_t kBytes = Format < 2 ? 1 : 2;
            float values[Wanted] = {};
            for (uint32_t i = 0; i < Given; i++) {
                values[i] = number<Format>(p + i * kBytes, scale);
            }
            std::memcpy(out, values, sizeof values);
        }
    }
}

template <uint32_t Mode, uint32_t Format>
void colors(const VertexColumn& column, const uint8_t* stream, uint8_t* out, uint32_t count) {
    const uint32_t size = column.size;
    const uint32_t stride = column.stride;
    const uint8_t* const base = column.base;
    const size_t step = column.step;
    const uint32_t mask = column.mask;
    uint32_t fixed;
    std::memcpy(&fixed, column.fixed, sizeof fixed);
    stream += column.in;
    out += column.out;
    for (; count != 0; count--, stream += size, out += stride) {
        uint32_t color;
        if constexpr (Format >= 5) {
            std::memcpy(&color, place<Mode>(stream, base, step), sizeof color);
        } else {
            uint8_t bytes[4];
            read_color(place<Mode>(stream, base, step), Format, bytes);
            std::memcpy(&color, bytes, sizeof color);
        }
        color = (color & mask) | fixed;
        std::memcpy(out, &color, sizeof color);
    }
}

template <uint32_t Bytes>
inline void constant(const VertexColumn& column, const uint8_t*, uint8_t* out, uint32_t count) {
    const uint32_t stride = column.stride;
    uint8_t fixed[Bytes];
    std::memcpy(fixed, column.fixed, Bytes);
    out += column.out;
    for (; count != 0; count--, out += stride) {
        std::memcpy(out, fixed, Bytes);
    }
}

/// `mask` has a bit for each matrix that the vertices name, the one for positions first.
inline void matrices(const VertexColumn& column, const uint8_t* stream, uint8_t* out, uint32_t count) {
    out += column.out;
    for (; count != 0; count--, stream += column.size, out += column.stride) {
        std::memcpy(out, column.fixed, sizeof column.fixed);
        const uint8_t* named = stream;
        for (uint32_t left = column.mask; left != 0; left &= left - 1) {
            out[__builtin_ctz(left)] = *named++ & 0x3F;
        }
    }
}

template <uint32_t Mode, uint32_t Given, uint32_t Wanted>
VertexColumn::Unpack numbers_as(uint32_t format) {
    switch (format) {
    case 0: return numbers<Mode, 0, Given, Wanted>;
    case 1: return numbers<Mode, 1, Given, Wanted>;
    case 2: return numbers<Mode, 2, Given, Wanted>;
    case 3: return numbers<Mode, 3, Given, Wanted>;
    default: return numbers<Mode, 4, Given, Wanted>;
    }
}

template <uint32_t Given, uint32_t Wanted>
VertexColumn::Unpack numbers_from(uint32_t mode, uint32_t format) {
    return mode == kDirect ? numbers_as<kDirect, Given, Wanted>(format) : mode == kIndex8 ? numbers_as<kIndex8, Given, Wanted>(format) : numbers_as<kIndex16, Given, Wanted>(format);
}

template <uint32_t Mode>
VertexColumn::Unpack colors_as(uint32_t format) {
    switch (format) {
    case 0: return colors<Mode, 0>;
    case 1:
    case 2: return colors<Mode, 1>;
    case 3: return colors<Mode, 3>;
    case 4: return colors<Mode, 4>;
    default: return colors<Mode, 5>;
    }
}

inline VertexColumn::Unpack colors_from(uint32_t mode, uint32_t format) {
    return mode == kDirect ? colors_as<kDirect>(format) : mode == kIndex8 ? colors_as<kIndex8>(format) : colors_as<kIndex16>(format);
}

}

/// False if one of the arrays reaches past the end of memory. Then every single place has to be looked at.
/// `arrays` are those of position, normal, the two colors and the texture coordinates, in this order.
inline bool plan_vertices(VertexPlan& plan, const Layout& layout, const VertexArray* arrays, const VertexWants& wants) {
    plan.count = 0;
    bool inside = true;
    uint32_t in = (layout.position_matrix ? 1 : 0) + static_cast<uint32_t>(__builtin_popcount(layout.texture_matrices));
    auto add = [&](uint32_t out) -> VertexColumn& {
        VertexColumn& column = plan.columns[plan.count++];
        column = VertexColumn();
        column.in = in;
        column.size = layout.size;
        column.out = out;
        column.stride = wants.stride;
        return column;
    };
    auto from = [&](VertexColumn& column, const Element& element, uint32_t array) {
        if (element.mode == kDirect) {
            return;
        }
        const VertexArray& source = arrays[array];
        const size_t last = (element.mode == kIndex8 ? 0xFF : 0xFFFF) * source.stride;
        inside &= (source.address & kAddressMask) + last + kArrayReadMargin <= kPhysicalSize;
        column.base = source.base;
        column.step = source.stride;
    };
    const uint32_t normal_at = 20;
    const uint32_t indices_at = normal_at + (wants.normal ? 12 : 0);
    const uint32_t inputs_at = indices_at + (wants.indices ? 12 : 0);

    VertexColumn& position = add(0);
    position.unpack = columns::constant<12>;
    if (layout.position.mode != kNone) {
        from(position, layout.position, 0);
        position.scale = kShiftScale[layout.position.shift];
        position.unpack = layout.position.components == 3 ? columns::numbers_from<3, 3>(layout.position.mode, layout.position.format)
                                                          : columns::numbers_from<2, 3>(layout.position.mode, layout.position.format);
    }
    in += element_size(layout.position);

    if (wants.normal) {
        VertexColumn& normal = add(normal_at);
        const float up[3] = {0.0f, 0.0f, 1.0f};
        std::memcpy(normal.fixed, up, sizeof up);
        normal.unpack = columns::constant<12>;
        if (layout.normal.mode != kNone) {
            constexpr uint32_t kShifts[4] = {7, 6, 15, 14};
            from(normal, layout.normal, 1);
            normal.scale = layout.normal.format < 4 ? kShiftScale[kShifts[layout.normal.format]] : 1.0f;
            normal.unpack = columns::numbers_from<3, 3>(layout.normal.mode, layout.normal.format);
        }
    }
    in += element_size(layout.normal);

    for (uint32_t k = 0; k < 2; k++) {
        VertexColumn& color = add(12 + 4 * k);
        uint32_t fixed;
        std::memcpy(&fixed, wants.material[k], sizeof fixed);
        color.unpack = columns::constant<4>;
        if (layout.color[k].mode != kNone && wants.from_vertex[k] != 0) {
            from(color, layout.color[k], 2 + k);
            color.mask = wants.from_vertex[k];
            fixed &= ~color.mask;
            color.unpack = columns::colors_from(layout.color[k].mode, layout.color[k].format);
        }
        std::memcpy(color.fixed, &fixed, sizeof fixed);
        in += element_size(layout.color[k]);
    }

    if (wants.indices) {
        VertexColumn& named = add(indices_at);
        named.in = 0;
        named.mask = (layout.position_matrix ? 1u : 0u) | (layout.texture_matrices << 1);
        named.fixed[0] = static_cast<uint8_t>(wants.position_matrix);
        for (uint32_t k = 0; k < kTexCoordCount; k++) {
            named.fixed[1 + k] = static_cast<uint8_t>(wants.texture_matrix[k]);
        }
        named.unpack = columns::matrices;
    }

    for (uint32_t k = 0; k < wants.inputs; k++) {
        const Element& element = layout.texture[k];
        VertexColumn& texture = add(inputs_at + 8 * k);
        texture.unpack = columns::constant<8>;
        if (element.mode != kNone) {
            from(texture, element, 4 + k);
            texture.scale = kShiftScale[element.shift];
            texture.unpack = element.components == 2 ? columns::numbers_from<2, 2>(element.mode, element.format) : columns::numbers_from<1, 2>(element.mode, element.format);
        }
        in += element_size(element);
    }
    return inside;
}

inline void unpack_vertices(const VertexPlan& plan, const uint8_t* stream, uint8_t* out, uint32_t count) {
    for (uint32_t i = 0; i < plan.count; i++) {
        plan.columns[i].unpack(plan.columns[i], stream, out, count);
    }
}

}
