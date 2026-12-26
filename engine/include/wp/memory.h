#pragma once

#include <cstdint>
#include <cstring>

// Set for the translated code only (WP_FAST_GUEST in game/CMakeLists.txt): code that also reaches guest memory through
// plain integer pointers must not see the types below.
#ifdef WP_FAST_GUEST
#define WP_GUEST_INLINE inline __attribute__((always_inline))
// Rarely run: the compiler moves the calls to these out of the way of the code that runs all the time.
#define WP_GUEST_RARE [[gnu::cold]]
// Reached directly instead of through the table of addresses that position-independent code uses for other files.
#define WP_GUEST_DIRECT __attribute__((visibility("hidden")))
#else
#define WP_GUEST_INLINE inline
#define WP_GUEST_RARE
#define WP_GUEST_DIRECT
#endif

namespace wp {

constexpr uint32_t kAddressMask = 0x1FFFFFFF;
constexpr uint32_t kLockedCacheBase = 0xE0000000;
constexpr uint32_t kLockedCacheSize = 0x4000;
constexpr uint32_t kPhysicalSize = 0x14000000;
constexpr size_t kMemorySize = kPhysicalSize + kLockedCacheSize;

#ifdef WP_FAST_GUEST
// It is set before any translated code runs, so that code may keep it in a register.
extern WP_GUEST_DIRECT uint8_t* const g_memory;
#else
extern uint8_t* g_memory;
#endif

#ifdef WP_FAST_GUEST
// Guest memory as types nothing else uses: the compiler then knows a guest store cannot change a register in Cpu. All
// widths go through one union, since guest accesses of different widths may overlap.
enum GuestByte : uint8_t {};
enum GuestHalf : uint16_t {};
enum GuestWord : uint32_t {};
enum GuestWide : uint64_t {};
union __attribute__((packed)) GuestCell {
    GuestByte byte;
    GuestHalf half;
    GuestWord word;
    GuestWide wide;
};
WP_GUEST_INLINE void load_guest(uint8_t& value, const uint8_t* at) { value = reinterpret_cast<const GuestCell*>(at)->byte; }
WP_GUEST_INLINE void load_guest(uint16_t& value, const uint8_t* at) { value = reinterpret_cast<const GuestCell*>(at)->half; }
WP_GUEST_INLINE void load_guest(uint32_t& value, const uint8_t* at) { value = reinterpret_cast<const GuestCell*>(at)->word; }
WP_GUEST_INLINE void load_guest(uint64_t& value, const uint8_t* at) { value = reinterpret_cast<const GuestCell*>(at)->wide; }
WP_GUEST_INLINE void store_guest(uint8_t* at, uint8_t value) { reinterpret_cast<GuestCell*>(at)->byte = static_cast<GuestByte>(value); }
WP_GUEST_INLINE void store_guest(uint8_t* at, uint16_t value) { reinterpret_cast<GuestCell*>(at)->half = static_cast<GuestHalf>(value); }
WP_GUEST_INLINE void store_guest(uint8_t* at, uint32_t value) { reinterpret_cast<GuestCell*>(at)->word = static_cast<GuestWord>(value); }
WP_GUEST_INLINE void store_guest(uint8_t* at, uint64_t value) { reinterpret_cast<GuestCell*>(at)->wide = static_cast<GuestWide>(value); }
#else
template <typename T>
inline void load_guest(T& value, const uint8_t* at) {
    std::memcpy(&value, at, sizeof value);
}
template <typename T>
inline void store_guest(uint8_t* at, T value) {
    std::memcpy(at, &value, sizeof value);
}
#endif

constexpr uint32_t kFifoAddress = 0xCC008000;

namespace mmio {
WP_GUEST_RARE uint16_t read16(uint32_t address);
WP_GUEST_RARE uint32_t read32(uint32_t address);
WP_GUEST_RARE void write8(uint32_t address, uint8_t value);
WP_GUEST_RARE void write16(uint32_t address, uint16_t value);
WP_GUEST_RARE void write32(uint32_t address, uint32_t value);
WP_GUEST_RARE void write64(uint32_t address, uint64_t value);
}

constexpr uint32_t kSlowAddresses = 0xCC000000;

constexpr bool slow_address(uint32_t address) {
#ifdef WP_FAST_GUEST
    // One instruction instead of three. It also sends uncached memory (0xC0000000) the slow way, which handles it.
    return (address & 0x40000000) != 0;
#else
    return address >= kSlowAddresses;
#endif
}

WP_GUEST_INLINE uint8_t* host(uint32_t address) {
    if ((address & 0xF0000000) == kLockedCacheBase) {
        return g_memory + kPhysicalSize + (address & (kLockedCacheSize - 1));
    }
    return g_memory + (address & kAddressMask);
}

#ifdef WP_FAST_GUEST
[[gnu::cold, gnu::noinline]] inline uint8_t* rare_host(uint32_t address) {
    return host(address);
}

// For the accesses below that have no slow path of their own.
WP_GUEST_INLINE uint8_t* place(uint32_t address) {
    return __builtin_expect(slow_address(address), 0) ? rare_host(address) : g_memory + (address & kAddressMask);
}
#else
inline uint8_t* place(uint32_t address) {
    return host(address);
}
#endif

WP_GUEST_INLINE uint8_t rd8(uint32_t address) {
    uint8_t value;
    load_guest(value, place(address));
    return value;
}

WP_GUEST_INLINE uint16_t rd16(uint32_t address) {
    if (__builtin_expect(slow_address(address), 0)) {
        return mmio::read16(address);
    }
    uint16_t value;
    load_guest(value, g_memory + (address & kAddressMask));
    return __builtin_bswap16(value);
}

WP_GUEST_INLINE uint32_t rd32(uint32_t address) {
    if (__builtin_expect(slow_address(address), 0)) {
        return mmio::read32(address);
    }
    uint32_t value;
    load_guest(value, g_memory + (address & kAddressMask));
    return __builtin_bswap32(value);
}

WP_GUEST_INLINE uint64_t rd64(uint32_t address) {
    uint64_t value;
    load_guest(value, place(address));
    return __builtin_bswap64(value);
}

WP_GUEST_INLINE uint16_t rd16_reversed(uint32_t address) {
    uint16_t value;
    load_guest(value, place(address));
    return value;
}

WP_GUEST_INLINE uint32_t rd32_reversed(uint32_t address) {
    uint32_t value;
    load_guest(value, place(address));
    return value;
}

WP_GUEST_INLINE void wr8(uint32_t address, uint8_t value) {
    if (__builtin_expect(slow_address(address), 0)) {
        mmio::write8(address, value);
        return;
    }
    store_guest(g_memory + (address & kAddressMask), value);
}

WP_GUEST_INLINE void wr16(uint32_t address, uint16_t value) {
    if (__builtin_expect(slow_address(address), 0)) {
        mmio::write16(address, value);
        return;
    }
    value = __builtin_bswap16(value);
    store_guest(g_memory + (address & kAddressMask), value);
}

WP_GUEST_INLINE void wr32(uint32_t address, uint32_t value) {
    if (__builtin_expect(slow_address(address), 0)) {
        mmio::write32(address, value);
        return;
    }
    value = __builtin_bswap32(value);
    store_guest(g_memory + (address & kAddressMask), value);
}

WP_GUEST_INLINE void wr64(uint32_t address, uint64_t value) {
    if (__builtin_expect(slow_address(address), 0)) {
        mmio::write64(address, value);
        return;
    }
    value = __builtin_bswap64(value);
    store_guest(g_memory + (address & kAddressMask), value);
}

WP_GUEST_INLINE void wr16_reversed(uint32_t address, uint16_t value) {
    store_guest(place(address), value);
}

WP_GUEST_INLINE void wr32_reversed(uint32_t address, uint32_t value) {
    store_guest(place(address), value);
}

WP_GUEST_INLINE float rdf32(uint32_t address) {
    uint32_t bits = rd32(address);
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

WP_GUEST_INLINE double rdf64(uint32_t address) {
    uint64_t bits = rd64(address);
    double value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

WP_GUEST_INLINE void wrf32(uint32_t address, float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    wr32(address, bits);
}

WP_GUEST_INLINE void wrf64(uint32_t address, double value) {
    uint64_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    wr64(address, bits);
}

namespace gx {

/// Where the next value for the graphics pipe goes. The translated code writes it there itself, up to the limit; everything
/// beyond that is up to push8() and the others (gpu/gx.cpp).
struct Pipe {
    uint8_t* at;       // null while the pipe is closed
    uint8_t* limit;    // 8 bytes before the end of the room there is; null while the pipe is closed
    uint8_t* after_bp; // equal to at when the last value was the command byte of a BP register write
};
extern WP_GUEST_DIRECT Pipe g_pipe;
constexpr uint8_t kPipeBpCommand = 0x61;
constexpr uint32_t kPipeTokenRegister = 0x48; // Writes of this BP register are counted, so they go through push32().

}

#ifdef WP_FAST_GUEST
namespace gx {
void push8(uint8_t value);
void push16(uint16_t value);
void push32(uint32_t value);
}

// recompiler/localize.py uses these where the kind of address is known. *_ram: relative to the stack pointer or the small
// data areas, which are always in memory.
WP_GUEST_INLINE uint8_t* ram(uint32_t address) { return g_memory + (address & kAddressMask); }
WP_GUEST_INLINE uint8_t rd8_ram(uint32_t address) { uint8_t v; load_guest(v, ram(address)); return v; }
WP_GUEST_INLINE uint16_t rd16_ram(uint32_t address) { uint16_t v; load_guest(v, ram(address)); return __builtin_bswap16(v); }
WP_GUEST_INLINE uint32_t rd32_ram(uint32_t address) { uint32_t v; load_guest(v, ram(address)); return __builtin_bswap32(v); }
WP_GUEST_INLINE uint64_t rd64_ram(uint32_t address) { uint64_t v; load_guest(v, ram(address)); return __builtin_bswap64(v); }
WP_GUEST_INLINE void wr8_ram(uint32_t address, uint8_t value) { store_guest(ram(address), value); }
WP_GUEST_INLINE void wr16_ram(uint32_t address, uint16_t value) { store_guest(ram(address), static_cast<uint16_t>(__builtin_bswap16(value))); }
WP_GUEST_INLINE void wr32_ram(uint32_t address, uint32_t value) { store_guest(ram(address), static_cast<uint32_t>(__builtin_bswap32(value))); }
WP_GUEST_INLINE void wr64_ram(uint32_t address, uint64_t value) { store_guest(ram(address), static_cast<uint64_t>(__builtin_bswap64(value))); }
WP_GUEST_INLINE float rdf32_ram(uint32_t address) { uint32_t b = rd32_ram(address); float v; std::memcpy(&v, &b, sizeof v); return v; }
WP_GUEST_INLINE double rdf64_ram(uint32_t address) { uint64_t b = rd64_ram(address); double v; std::memcpy(&v, &b, sizeof v); return v; }
WP_GUEST_INLINE void wrf32_ram(uint32_t address, float value) { uint32_t b; std::memcpy(&b, &value, sizeof b); wr32_ram(address, b); }
WP_GUEST_INLINE void wrf64_ram(uint32_t address, double value) { uint64_t b; std::memcpy(&b, &value, sizeof b); wr64_ram(address, b); }

namespace gx {

WP_GUEST_INLINE void put8(uint8_t value) {
    uint8_t* at = g_pipe.at;
    if (__builtin_expect(at >= g_pipe.limit, 0)) {
        push8(value);
        return;
    }
    store_guest(at, value);
    g_pipe.at = at + sizeof value;
    if (value == kPipeBpCommand) {
        g_pipe.after_bp = at + sizeof value;
    }
}
WP_GUEST_INLINE void put16(uint16_t value) {
    uint8_t* at = g_pipe.at;
    if (__builtin_expect(at >= g_pipe.limit, 0)) {
        push16(value);
        return;
    }
    store_guest(at, __builtin_bswap16(value));
    g_pipe.at = at + sizeof value;
}
WP_GUEST_INLINE void put32(uint32_t value) {
    uint8_t* at = g_pipe.at;
    if (__builtin_expect(at >= g_pipe.limit || (value >> 24) == kPipeTokenRegister, 0)) {
        push32(value);
        return;
    }
    store_guest(at, __builtin_bswap32(value));
    g_pipe.at = at + sizeof value;
}

}

// *_fifo: almost certainly a value for the graphics command pipe.
WP_GUEST_INLINE void wr8_fifo(uint32_t address, uint8_t value) {
    if (__builtin_expect(address == kFifoAddress, 1)) gx::put8(value); else wr8(address, value);
}
WP_GUEST_INLINE void wr16_fifo(uint32_t address, uint16_t value) {
    if (__builtin_expect(address == kFifoAddress, 1)) gx::put16(value); else wr16(address, value);
}
WP_GUEST_INLINE void wr32_fifo(uint32_t address, uint32_t value) {
    if (__builtin_expect(address == kFifoAddress, 1)) gx::put32(value); else wr32(address, value);
}
WP_GUEST_INLINE void wrf32_fifo(uint32_t address, float value) { uint32_t b; std::memcpy(&b, &value, sizeof b); wr32_fifo(address, b); }

// Two floats side by side, as the paired single instructions use them.
typedef uint8_t PairBytes __attribute__((vector_size(8)));
struct FloatPair {
    float first;
    float second;
};
WP_GUEST_INLINE FloatPair rdf32_pair(uint32_t address) {
    if (__builtin_expect(slow_address(address), 0)) {
        return {rdf32(address), rdf32(address + 4)};
    }
    uint64_t bits;
    load_guest(bits, ram(address));
    PairBytes bytes;
    std::memcpy(&bytes, &bits, sizeof bytes);
    bytes = __builtin_shuffle(bytes, PairBytes{3, 2, 1, 0, 7, 6, 5, 4});
    FloatPair pair;
    std::memcpy(&pair, &bytes, sizeof pair);
    return pair;
}
WP_GUEST_INLINE void wrf32_pair(uint32_t address, float first, float second) {
    if (__builtin_expect(slow_address(address), 0)) {
        wrf32(address, first);
        wrf32(address == kFifoAddress ? address : address + 4, second);
        return;
    }
    FloatPair pair{first, second};
    PairBytes bytes;
    std::memcpy(&bytes, &pair, sizeof bytes);
    bytes = __builtin_shuffle(bytes, PairBytes{3, 2, 1, 0, 7, 6, 5, 4});
    uint64_t bits;
    std::memcpy(&bits, &bytes, sizeof bits);
    store_guest(ram(address), bits);
}
#endif

inline void dcbz(uint32_t address) {
    std::memset(host(address & ~31u), 0, 32);
}

}
