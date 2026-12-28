#pragma once

#include <cstdint>
#include <cstring>

#include "wp/memory.h"

/// The matrix functions of matrix.h for callers whose registers are locals (recompiler/lift.py): the addresses are parameters.
/// They return false, having done nothing, when an address is not in main memory or the case is one the translated function
/// has to deal with. The first quantization register is 0 (lift.py makes sure of that).
namespace wp::game::direct {

constexpr uint32_t kMatrixBytes = 0x30;

// matrix.cpp
bool matrix_concat(uint32_t a, uint32_t b, uint32_t to);
bool matrix_transform_point(uint32_t matrix, uint32_t from, uint32_t to);
// For the locked cache, or any two places.
bool matrix_copy_elsewhere(uint32_t from, uint32_t to);
bool matrix_to_rotation_elsewhere(uint32_t to, uint32_t from);

/// Cached main memory: the uppermost two bits are 1 and 0.
WP_GUEST_INLINE bool in_main_memory(uint32_t address) { return address >> 30 == 2; }

WP_GUEST_INLINE bool matrix_copy(uint32_t from, uint32_t to) {
    if (__builtin_expect(!in_main_memory(from) || !in_main_memory(to) || (from != to && from - to + (kMatrixBytes - 1) < 2 * kMatrixBytes - 1), 0)) {
        return matrix_copy_elsewhere(from, to);
    }
    typedef uint8_t Bytes[kMatrixBytes];
    Bytes rows;
    std::memcpy(rows, ram(from), sizeof rows);
    std::memcpy(ram(to), rows, sizeof rows);
    return true;
}

WP_GUEST_INLINE bool matrix_identity(uint32_t to) {
    if (__builtin_expect(!in_main_memory(to), 0)) {
        return false;
    }
    constexpr uint32_t kOne = 0x0000803F; // 1.0f as it lies in the game's memory
    constexpr uint32_t rows[12] = {kOne, 0, 0, 0, 0, kOne, 0, 0, 0, 0, kOne, 0};
    std::memcpy(ram(to), rows, sizeof rows);
    return true;
}

WP_GUEST_INLINE bool matrix_to_rotation(uint32_t to, uint32_t from) {
    if (__builtin_expect(!in_main_memory(from) || !in_main_memory(to), 0)) {
        return matrix_to_rotation_elsewhere(to, from);
    }
    uint8_t rows[3][12];
    const uint8_t* const matrix = ram(from);
    std::memcpy(rows[0], matrix, 12);
    std::memcpy(rows[1], matrix + 16, 12);
    std::memcpy(rows[2], matrix + 32, 12);
    std::memcpy(ram(to), rows, sizeof rows);
    return true;
}

}
