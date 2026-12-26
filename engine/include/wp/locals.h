#pragma once

#include <bit>

#include "wp/cpu.h"
#ifdef __3DS__
#include "wp/pipe.h"
#endif

namespace wp::local {

constexpr uint32_t kPastCached = 0xC0000000;

[[gnu::always_inline]] constexpr bool outside_cached(uint32_t address) {
    return __builtin_expect(address >= kPastCached, 0);
}

[[gnu::always_inline]] inline bool is_pipe(uint32_t address) {
#ifdef __3DS__
    return __builtin_constant_p(address) && address == kFifoAddress;
#else
    return false;
#endif
}

template <typename T> [[gnu::always_inline]] inline void push_pipe(T value) {
#ifdef __3DS__
    gx::push_fast(value);
#endif
}

[[gnu::cold]] uint8_t rd8_outside(uint32_t address);
[[gnu::cold]] void wr8_outside(uint32_t address, uint8_t value);
[[gnu::cold]] uint16_t rd16_outside(uint32_t address);
[[gnu::cold]] void wr16_outside(uint32_t address, uint16_t value);
[[gnu::cold]] uint32_t rd32_outside(uint32_t address);
[[gnu::cold]] void wr32_outside(uint32_t address, uint32_t value);
[[gnu::cold]] uint64_t rd64_outside(uint32_t address);
[[gnu::cold]] void wr64_outside(uint32_t address, uint64_t value);

[[gnu::always_inline]] inline uint8_t rd8(uint32_t address) {
    return outside_cached(address) ? rd8_outside(address) : ram_rd8(address);
}

[[gnu::always_inline]] inline void wr8(uint32_t address, uint8_t value) {
    if (is_pipe(address)) {
        push_pipe(value);
        return;
    }
    outside_cached(address) ? wr8_outside(address, value) : ram_wr8(address, value);
}

[[gnu::always_inline]] inline uint16_t rd16(uint32_t address) {
    return outside_cached(address) ? rd16_outside(address) : ram_rd16(address);
}

[[gnu::always_inline]] inline void wr16(uint32_t address, uint16_t value) {
    if (is_pipe(address)) {
        push_pipe(value);
        return;
    }
    outside_cached(address) ? wr16_outside(address, value) : ram_wr16(address, value);
}

[[gnu::always_inline]] inline uint32_t rd32(uint32_t address) {
    return outside_cached(address) ? rd32_outside(address) : ram_rd32(address);
}

[[gnu::always_inline]] inline void wr32(uint32_t address, uint32_t value) {
    if (is_pipe(address)) {
        push_pipe(value);
        return;
    }
    outside_cached(address) ? wr32_outside(address, value) : ram_wr32(address, value);
}

[[gnu::always_inline]] inline float rdf32(uint32_t address) {
    return std::bit_cast<float>(rd32(address));
}

[[gnu::always_inline]] inline void wrf32(uint32_t address, float value) {
    wr32(address, std::bit_cast<uint32_t>(value));
}

[[gnu::always_inline]] inline double rdf64(uint32_t address) {
    return outside_cached(address) ? std::bit_cast<double>(rd64_outside(address)) : ram_rdf64(address);
}

[[gnu::always_inline]] inline void wrf64(uint32_t address, double value) {
    outside_cached(address) ? wr64_outside(address, std::bit_cast<uint64_t>(value)) : ram_wrf64(address, value);
}

[[gnu::always_inline]] inline uint32_t memory_bank(uint32_t address) {
#ifdef WP_COMPACT_MEMORY
    return (address & 0x0FFFFFFF) >= kMem2Offset ? 0x10000000u : 0;
#else
    return address & 0x30000000u;
#endif
}

[[gnu::always_inline]] inline uint32_t add_carry(uint8_t& carry, uint32_t a, uint32_t b, uint32_t extra) {
    uint64_t sum = static_cast<uint64_t>(a) + b + extra;
    carry = static_cast<uint8_t>(sum >> 32);
    return static_cast<uint32_t>(sum);
}

[[gnu::always_inline]] inline uint32_t add_extended(uint8_t& carry, uint32_t a, uint32_t b) {
    return add_carry(carry, a, b, carry);
}

[[gnu::always_inline]] inline uint32_t sub_carry(uint8_t& carry, uint32_t a, uint32_t b) {
    return add_carry(carry, ~a, b, 1);
}

[[gnu::always_inline]] inline uint32_t sub_extended(uint8_t& carry, uint32_t a, uint32_t b) {
    return add_carry(carry, ~a, b, carry);
}

[[gnu::always_inline]] inline uint32_t sraw(uint8_t& carry, uint32_t value, uint32_t amount) {
    amount &= 0x3F;
    int32_t number = static_cast<int32_t>(value);
    if (amount > 31) {
        carry = number < 0;
        return static_cast<uint32_t>(number >> 31);
    }
    carry = number < 0 && (value & ((1u << amount) - 1)) != 0;
    return static_cast<uint32_t>(number >> amount);
}

[[gnu::always_inline]] inline void pair(double& first, double& second, double x, double y) {
    first = x;
    second = y;
}

[[gnu::always_inline]] inline void single_pair(double& first, double& second, double x, double y) {
    first = round_single(x);
    second = round_single(y);
}

[[gnu::always_inline]] inline void store_pair(uint32_t address, double first, double second) {
    wrf32(address, static_cast<float>(first));
    wrf32(address == kFifoAddress ? address : address + 4, static_cast<float>(second));
}

inline void load_quantized(const Cpu& c, double& first, double& second, uint32_t address, uint32_t w, uint32_t index) {
    uint32_t gqr = c.spr[kSprGqr0 + index];
    uint32_t type = (gqr >> 16) & 7;
    uint32_t scale = (gqr >> 24) & 0x3F;
    uint32_t size = 0;
    first = dequantize(address, type, scale, size);
    second = w ? 1.0 : dequantize(address + size, type, scale, size);
}

inline void store_quantized(const Cpu& c, double first, double second, uint32_t address, uint32_t w, uint32_t index) {
    uint32_t gqr = c.spr[kSprGqr0 + index];
    uint32_t type = gqr & 7;
    uint32_t scale = (gqr >> 8) & 0x3F;
    uint32_t size = 0;
    quantize(address, static_cast<float>(first), type, scale, size);
    if (!w) {
        quantize(address == kFifoAddress ? address : address + size, static_cast<float>(second), type, scale, size);
    }
}

}
