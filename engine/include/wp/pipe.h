#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace wp::gx {

constexpr size_t kPipeBlock = 64;

struct Pipe {
    uint8_t* at;
    uint8_t* end;
};

extern Pipe g_pipe;

void push_slow(uint32_t value, unsigned bytes);
void push_block_slow(const void* data, size_t bytes);

template <typename T> [[gnu::always_inline]] inline void push_fast(T value) {
    uint8_t* at = g_pipe.at;
    if (__builtin_expect(at >= g_pipe.end, 0)) {
        push_slow(value, sizeof value);
        return;
    }
    if constexpr (sizeof value == 2) {
        value = __builtin_bswap16(value);
    } else if constexpr (sizeof value == 4) {
        value = __builtin_bswap32(value);
    }
    std::memcpy(at, &value, sizeof value);
    g_pipe.at = at + sizeof value;
}

template <size_t Bytes> inline void push_block(const void* data) {
    static_assert(Bytes <= kPipeBlock);
    uint8_t* at = g_pipe.at;
    if (__builtin_expect(at >= g_pipe.end, 0)) {
        push_block_slow(data, Bytes);
        return;
    }
    std::memcpy(at, data, Bytes);
    g_pipe.at = at + Bytes;
}

}
