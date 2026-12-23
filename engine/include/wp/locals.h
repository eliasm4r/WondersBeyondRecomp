#pragma once

#include "wp/cpu.h"

namespace wp::local {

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
