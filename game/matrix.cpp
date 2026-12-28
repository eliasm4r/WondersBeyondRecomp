#include "addresses.h"
#include "matrix.h"
#include "matrix_direct.h"

#include <cstdint>
#include <cstring>

#ifdef __aarch64__
#include <arm_neon.h>
#endif

#include "wp/gx.h"
#include "wp/memory.h"
#include "wp/threads.h"

namespace wp::game {

namespace {

using namespace address;
using Row = float __attribute__((vector_size(16)));
using Pair = float __attribute__((vector_size(8)));
using RowBytes = uint8_t __attribute__((vector_size(16)));
using PairBytes8 = uint8_t __attribute__((vector_size(8)));

constexpr uint32_t kMatrixSize = 0x30;
constexpr uint32_t kGqr0 = 912;

// Where an address lies in memory: main memory or the locked cache, where the game does most of its matrix work. Null for
// anything else, such as device registers.
inline uint8_t* place_of(uint32_t address, uint32_t size) {
    if (address - 0x80000000u < kPhysicalSize - size) {
        return WP_MEMORY + (address & kAddressMask);
    }
    if (address - kLockedCacheBase < kLockedCacheSize - size) {
        return WP_MEMORY + kPhysicalSize + (address - kLockedCacheBase);
    }
    return nullptr;
}

inline bool usual(const Cpu& c) {
    return __builtin_expect(c.spr[kGqr0] == 0 && g_resume_address == 0, 1);
}

// Two places of these sizes share bytes. The same place twice is fine where a function reads all it needs first.
inline bool overlap(const uint8_t* a, uint32_t a_size, const uint8_t* b, uint32_t b_size) {
    return a < b + b_size && b < a + a_size;
}

inline Row load_row(const uint8_t* from) {
    RowBytes bytes;
    std::memcpy(&bytes, from, sizeof bytes);
    bytes = __builtin_shufflevector(bytes, bytes, 3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12);
    return reinterpret_cast<Row>(bytes);
}

inline void store_row(uint8_t* to, Row row) {
    RowBytes bytes = reinterpret_cast<RowBytes>(row);
    bytes = __builtin_shufflevector(bytes, bytes, 3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12);
    std::memcpy(to, &bytes, sizeof bytes);
}

inline float load_float(const uint8_t* from) {
    uint32_t bits;
    std::memcpy(&bits, from, sizeof bits);
    bits = __builtin_bswap32(bits);
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

inline void store_float(uint8_t* to, float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    bits = __builtin_bswap32(bits);
    std::memcpy(to, &bits, sizeof bits);
}

// a * b + c with one rounding, as the console's paired singles do it.
inline Row fused(Row a, Row b, Row c) {
#ifdef __aarch64__
    return reinterpret_cast<Row>(vfmaq_f32(reinterpret_cast<float32x4_t>(c), reinterpret_cast<float32x4_t>(a), reinterpret_cast<float32x4_t>(b)));
#else
    Row result;
    for (int i = 0; i < 4; i++) {
        result[i] = __builtin_fmaf(a[i], b[i], c[i]);
    }
    return result;
#endif
}

template <int kLane>
inline Row all(Row a) {
    return __builtin_shufflevector(a, a, kLane, kLane, kLane, kLane);
}

// One row of a times the matrix b. The last step only concerns the two right columns in the original as well: adding
// 0 * x to the others would turn -0 into 0. `end` is the row's part of a for that step, `unit` the constant 0, 1.
inline Row concat_row(Row a, Row b0, Row b1, Row b2, Row end, Row unit) {
    Row sum = b0 * all<0>(a);
    sum = fused(b1, all<1>(a), sum);
    sum = fused(b2, all<2>(a), sum);
    Row moved = fused(unit, end, sum);
    return __builtin_shufflevector(sum, moved, 0, 1, 6, 7);
}

// The constant 0, 1 the program keeps for the translation, in the two right columns.
inline Row load_unit(const uint8_t* from) {
    float zero = load_float(from);
    float one = load_float(from + 4);
    return Row{zero, one, zero, one};
}

// x * row[0] + z * row[2] in one half, y * row[1] + 1 * row[3] in the other, and their sum.
inline float transform_row(Row row, Row xy, Row z1) {
    Row product = row * xy;
    Row right = __builtin_shufflevector(row, row, 2, 3, 2, 3);
    Row sum = fused(right, z1, product);
    return sum[0] + sum[1];
}

}

bool matrix_copy(Cpu& c) {
    return usual(c) && direct::matrix_copy_elsewhere(c.r[3], c.r[4]);
}

bool direct::matrix_copy_elsewhere(uint32_t from_address, uint32_t to_address) {
    const uint8_t* from = place_of(from_address, kMatrixSize);
    uint8_t* to = place_of(to_address, kMatrixSize);
    if (!from || !to || (from != to && overlap(from, kMatrixSize, to, kMatrixSize))) {
        return false;
    }
    RowBytes rows[3];
    std::memcpy(rows, from, sizeof rows);
    std::memcpy(to, rows, sizeof rows);
    return true;
}

bool matrix_concat(Cpu& c) {
    return usual(c) && direct::matrix_concat(c.r[3], c.r[4], c.r[5]);
}

bool direct::matrix_concat(uint32_t a_address, uint32_t b_address, uint32_t to_address) {
    const uint8_t* a = place_of(a_address, kMatrixSize);
    const uint8_t* b = place_of(b_address, kMatrixSize);
    uint8_t* to = place_of(to_address, kMatrixSize);
    if (!a || !b || !to) {
        return false;
    }
    // Everything is read before anything is written, as in the original.
    const Row unit = load_unit(WP_MEMORY + (kMatrixUnit & kAddressMask));
    const Row a0 = load_row(a), a1 = load_row(a + 16), a2 = load_row(a + 32);
    const Row b0 = load_row(b), b1 = load_row(b + 16), b2 = load_row(b + 32);
    store_row(to, concat_row(a0, b0, b1, b2, all<3>(a0), unit));
    store_row(to + 16, concat_row(a1, b0, b1, b2, all<3>(a1), unit));
    store_row(to + 32, concat_row(a2, b0, b1, b2, all<3>(a2), unit));
    return true;
}

bool matrix_concat_array(Cpu& c) {
    const uint32_t count = c.r[6];
    if (count < 2 || count > 4096) {
        return false;
    }
    const uint32_t size = count * kMatrixSize;
    const uint8_t* a = place_of(c.r[3], kMatrixSize);
    const uint8_t* b = place_of(c.r[4], size);
    uint8_t* to = place_of(c.r[5], size);
    const uint8_t* constant = place_of(c.r[13] + 0xffffc308u, 8);
    if (!usual(c) || !a || !b || !to || !constant || (b != to && overlap(b, size, to, size))) {
        return false;
    }
    const Row unit = load_unit(constant);
    const Row a0 = load_row(a), a1 = load_row(a + 16), a2 = load_row(a + 32);
    // Here the original multiplies the constant by the two right columns, not by the last one twice.
    const Row end0 = __builtin_shufflevector(a0, a0, 2, 3, 2, 3);
    const Row end1 = __builtin_shufflevector(a1, a1, 2, 3, 2, 3);
    const Row end2 = __builtin_shufflevector(a2, a2, 2, 3, 2, 3);
    for (uint32_t i = 0; i < count; i++, b += kMatrixSize, to += kMatrixSize) {
        const Row b0 = load_row(b), b1 = load_row(b + 16), b2 = load_row(b + 32);
        store_row(to, concat_row(a0, b0, b1, b2, end0, unit));
        store_row(to + 16, concat_row(a1, b0, b1, b2, end1, unit));
        store_row(to + 32, concat_row(a2, b0, b1, b2, end2, unit));
    }
    return true;
}

bool matrix_identity(Cpu& c) {
    uint8_t* to = place_of(c.r[3], kMatrixSize);
    const uint8_t* zero_at = place_of(c.r[2] + kMatrixZero, 4);
    const uint8_t* one_at = place_of(c.r[2] + kMatrixOne, 4);
    if (!usual(c) || !to || !zero_at || !one_at) {
        return false;
    }
    const float zero = load_float(zero_at), one = load_float(one_at);
    store_row(to, Row{one, zero, zero, zero});
    store_row(to + 16, Row{zero, one, zero, zero});
    store_row(to + 32, Row{zero, zero, one, zero});
    return true;
}

bool matrix_transform_point(Cpu& c) {
    return usual(c) && direct::matrix_transform_point(c.r[3], c.r[4], c.r[5]);
}

bool direct::matrix_transform_point(uint32_t matrix_address, uint32_t from_address, uint32_t to_address) {
    const uint8_t* matrix = place_of(matrix_address, kMatrixSize);
    const uint8_t* from = place_of(from_address, 12);
    uint8_t* to = place_of(to_address, 12);
    // The original writes the first results before it has read the last row.
    if (!matrix || !from || !to || overlap(matrix, kMatrixSize, to, 12)) {
        return false;
    }
    const float x = load_float(from), y = load_float(from + 4), z = load_float(from + 8);
    const Row xy{x, y, x, y};
    const Row z1{z, 1.0f, z, 1.0f};
    const float moved[3] = {transform_row(load_row(matrix), xy, z1), transform_row(load_row(matrix + 16), xy, z1), transform_row(load_row(matrix + 32), xy, z1)};
    store_float(to, moved[0]);
    store_float(to + 4, moved[1]);
    store_float(to + 8, moved[2]);
    return true;
}

// Three rows of four into three of three: the translation is left out.
bool matrix_to_rotation(Cpu& c) {
    return usual(c) && direct::matrix_to_rotation_elsewhere(c.r[3], c.r[4]);
}

bool direct::matrix_to_rotation_elsewhere(uint32_t to_address, uint32_t from_address) {
    uint8_t* to = place_of(to_address, 36);
    const uint8_t* from = place_of(from_address, kMatrixSize);
    if (!to || !from) {
        return false;
    }
    uint8_t rows[36];
    std::memcpy(rows, from, 12);
    std::memcpy(rows + 12, from + 16, 12);
    std::memcpy(rows + 24, from + 32, 12);
    std::memcpy(to, rows, sizeof rows);
    return true;
}

bool matrix_move_by(Cpu& c) {
    uint8_t* to = place_of(c.r[3], kMatrixSize);
    const uint8_t* matrix = place_of(c.r[4], kMatrixSize);
    const uint8_t* by = place_of(c.r[5], 12);
    if (!usual(c) || !to || !matrix || !by) {
        return false;
    }
    const float x = load_float(by), y = load_float(by + 4), z = load_float(by + 8);
    const Row xy{x, y, x, y};
    const Row z1{z, 1.0f, z, 1.0f};
    Row rows[3] = {load_row(matrix), load_row(matrix + 16), load_row(matrix + 32)};
    for (Row& row : rows) {
        row[3] = transform_row(row, xy, z1);
    }
    store_row(to, rows[0]);
    store_row(to + 16, rows[1]);
    store_row(to + 32, rows[2]);
    return true;
}

bool matrix_scale_by(Cpu& c) {
    uint8_t* to = place_of(c.r[3], kMatrixSize);
    const uint8_t* matrix = place_of(c.r[4], kMatrixSize);
    const uint8_t* by = place_of(c.r[5], 12);
    if (!usual(c) || !to || !matrix || !by) {
        return false;
    }
    const Row scale{load_float(by), load_float(by + 4), load_float(by + 8), 1.0f};
    const Row rows[3] = {load_row(matrix), load_row(matrix + 16), load_row(matrix + 32)};
    store_row(to, rows[0] * scale);
    store_row(to + 16, rows[1] * scale);
    store_row(to + 32, rows[2] * scale);
    return true;
}

namespace {

void put32(uint8_t* to, uint32_t value) {
    value = __builtin_bswap32(value);
    std::memcpy(to, &value, sizeof value);
}

}

// A 3x4 matrix, or a 2x4 one, into the graphics chip's matrix memory.
bool send_position_matrix(Cpu& c) {
    const bool whole = c.r[5] == 0;
    const uint32_t size = whole ? 48 : 32;
    const uint8_t* matrix = place_of(c.r[3], size);
    if (!usual(c) || !matrix) {
        return false;
    }
    const uint32_t slot = c.r[4];
    const uint32_t address = slot < 0x40 ? slot << 2 : ((slot - 0x40) << 2) + 0x500;
    const uint32_t values = c.r[5] == 1 ? 8 : 12;
    uint8_t command[5 + 48];
    command[0] = 0x10;
    put32(command + 1, address | ((values - 1) << 16));
    std::memcpy(command + 5, matrix, size);
    gx::push_bytes(command, 5 + size);
    return true;
}

bool send_light(Cpu& c) {
    const uint8_t* light = place_of(c.r[3], 0x40);
    if (!usual(c) || !light) {
        return false;
    }
    const uint32_t slot = 31 - cntlzw(c.r[4]);
    uint8_t command[5 + 16 + 48] = {};
    command[0] = 0x10;
    put32(command + 1, (((slot << 4) & 0x70) + 0x600) | 0xf0000);
    std::memcpy(command + 17, light + 0xc, 4);
    std::memcpy(command + 21, light + 0x10, 48);
    gx::push_bytes(command, sizeof command);
    wr16(rd32(c.r[2] + kLightWritten) + 2, 1);
    return true;
}

}
