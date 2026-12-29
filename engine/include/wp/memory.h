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

// On the consoles a processor register that nothing else uses (-ffixed-x28 for the whole program, see CMakeLists.txt) holds
// g_memory while the game's thread runs, so that no access has to fetch it first. Libraries keep that register for their
// callers, as the calling convention asks of them. Only the translated code reads it: the engine's other threads (the one
// that reports a hang, for example) do not have it set.
#if defined(WP_MEMORY_REGISTER) && defined(WP_FAST_GUEST)
#define WP_MEMORY ::wp::g_memory_register
#else
#define WP_MEMORY ::wp::g_memory
#endif
#ifdef WP_MEMORY_REGISTER
register uint8_t* g_memory_register asm("x28");
/// Sets the register for the thread that runs the game, for as long as this lives. A fiber gets it when it is created.
struct MemoryRegister {
    MemoryRegister() : before(g_memory_register) { g_memory_register = g_memory; }
    ~MemoryRegister() { g_memory_register = before; }
    MemoryRegister(const MemoryRegister&) = delete;
    MemoryRegister& operator=(const MemoryRegister&) = delete;
    uint8_t* before;
};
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
    return __builtin_expect(slow_address(address), 0) ? rare_host(address) : WP_MEMORY + (address & kAddressMask);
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
    load_guest(value, WP_MEMORY + (address & kAddressMask));
    return __builtin_bswap16(value);
}

WP_GUEST_INLINE uint32_t rd32(uint32_t address) {
    if (__builtin_expect(slow_address(address), 0)) {
        return mmio::read32(address);
    }
    uint32_t value;
    load_guest(value, WP_MEMORY + (address & kAddressMask));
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
    store_guest(WP_MEMORY + (address & kAddressMask), value);
}

WP_GUEST_INLINE void wr16(uint32_t address, uint16_t value) {
    if (__builtin_expect(slow_address(address), 0)) {
        mmio::write16(address, value);
        return;
    }
    value = __builtin_bswap16(value);
    store_guest(WP_MEMORY + (address & kAddressMask), value);
}

WP_GUEST_INLINE void wr32(uint32_t address, uint32_t value) {
    if (__builtin_expect(slow_address(address), 0)) {
        mmio::write32(address, value);
        return;
    }
    value = __builtin_bswap32(value);
    store_guest(WP_MEMORY + (address & kAddressMask), value);
}

WP_GUEST_INLINE void wr64(uint32_t address, uint64_t value) {
    if (__builtin_expect(slow_address(address), 0)) {
        mmio::write64(address, value);
        return;
    }
    value = __builtin_bswap64(value);
    store_guest(WP_MEMORY + (address & kAddressMask), value);
}

WP_GUEST_INLINE void wr16_reversed(uint32_t address, uint16_t value) {
    store_guest(place(address), value);
}

WP_GUEST_INLINE void wr32_reversed(uint32_t address, uint32_t value) {
    store_guest(place(address), value);
}

// A word as it lies in guest memory, and as a float.
#if defined(WP_FAST_GUEST) && defined(__aarch64__)
// The bytes are turned around in the floating point registers: going through the others takes the processor longer.
WP_GUEST_INLINE float turned(float value) {
    asm("rev32 %0.8b, %1.8b" : "=w"(value) : "w"(value));
    return value;
}
WP_GUEST_INLINE double turned(double value) {
    asm("rev64 %0.8b, %1.8b" : "=w"(value) : "w"(value));
    return value;
}
WP_GUEST_INLINE float float_of_raw(uint32_t raw) { return turned(__builtin_bit_cast(float, raw)); }
WP_GUEST_INLINE uint32_t raw_of_float(float value) { return __builtin_bit_cast(uint32_t, turned(value)); }
WP_GUEST_INLINE double double_of_raw(uint64_t raw) { return turned(__builtin_bit_cast(double, raw)); }
WP_GUEST_INLINE uint64_t raw_of_double(double value) { return __builtin_bit_cast(uint64_t, turned(value)); }
#else
WP_GUEST_INLINE float float_of_raw(uint32_t raw) { return __builtin_bit_cast(float, __builtin_bswap32(raw)); }
WP_GUEST_INLINE uint32_t raw_of_float(float value) { return __builtin_bswap32(__builtin_bit_cast(uint32_t, value)); }
WP_GUEST_INLINE double double_of_raw(uint64_t raw) { return __builtin_bit_cast(double, __builtin_bswap64(raw)); }
WP_GUEST_INLINE uint64_t raw_of_double(double value) { return __builtin_bswap64(__builtin_bit_cast(uint64_t, value)); }
#endif

WP_GUEST_INLINE uint32_t rd32_raw(uint32_t address) {
    if (__builtin_expect(slow_address(address), 0)) {
        return __builtin_bswap32(mmio::read32(address));
    }
    uint32_t value;
    load_guest(value, WP_MEMORY + (address & kAddressMask));
    return value;
}

WP_GUEST_INLINE void wr32_raw(uint32_t address, uint32_t raw) {
    if (__builtin_expect(slow_address(address), 0)) {
        mmio::write32(address, __builtin_bswap32(raw));
        return;
    }
    store_guest(WP_MEMORY + (address & kAddressMask), raw);
}

WP_GUEST_INLINE float rdf32(uint32_t address) {
    return float_of_raw(rd32_raw(address));
}

WP_GUEST_INLINE double rdf64(uint32_t address) {
    uint64_t bits = rd64(address);
    double value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

WP_GUEST_INLINE void wrf32(uint32_t address, float value) {
    wr32_raw(address, raw_of_float(value));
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

// recompiler/localize.py and lift.py use these where the kind of address is known. *_ram: relative to the stack pointer or the
// small data areas, which are always in memory.
WP_GUEST_INLINE uint8_t* ram(uint32_t address) {
#ifdef WP_MEMORY_REGISTER
    // Written by hand, so that the compiler sees one pointer that no call can change: it then works it out, and checks the
    // address, once for all fields of an object.
    uint8_t* at;
    asm("add %0, x28, %w1, uxtw" : "=r"(at) : "r"(address & kAddressMask));
    return at;
#else
    return g_memory + (address & kAddressMask);
#endif
}
// The same for an address that is written in the code.
WP_GUEST_INLINE uint8_t* ram_fixed(uint32_t address) { return WP_MEMORY + (address & kAddressMask); }

// *_at: a place given by a register and the constant offset of the instruction. The address is checked and turned into a host
// pointer once for the register, which then serves every field of an object. An offset never leads from one kind of memory to
// another: it is at most 32 KB, and there is room on both sides of the guest's memory (app/main.cpp).
WP_GUEST_INLINE uint8_t* ram_at(uint32_t base, int32_t offset) { return ram(base) + offset; }

WP_GUEST_INLINE uint8_t get8(const uint8_t* at) { uint8_t v; load_guest(v, at); return v; }
WP_GUEST_INLINE uint16_t get16(const uint8_t* at) { uint16_t v; load_guest(v, at); return __builtin_bswap16(v); }
WP_GUEST_INLINE uint32_t get32(const uint8_t* at) { uint32_t v; load_guest(v, at); return __builtin_bswap32(v); }
WP_GUEST_INLINE uint32_t get32_raw(const uint8_t* at) { uint32_t v; load_guest(v, at); return v; }
WP_GUEST_INLINE uint64_t get64_raw(const uint8_t* at) { uint64_t v; load_guest(v, at); return v; }
WP_GUEST_INLINE uint64_t get64(const uint8_t* at) { uint64_t v; load_guest(v, at); return __builtin_bswap64(v); }
WP_GUEST_INLINE void set8(uint8_t* at, uint8_t value) { store_guest(at, value); }
WP_GUEST_INLINE void set16(uint8_t* at, uint16_t value) { store_guest(at, static_cast<uint16_t>(__builtin_bswap16(value))); }
WP_GUEST_INLINE void set32(uint8_t* at, uint32_t value) { store_guest(at, static_cast<uint32_t>(__builtin_bswap32(value))); }
WP_GUEST_INLINE void set32_raw(uint8_t* at, uint32_t raw) { store_guest(at, raw); }
WP_GUEST_INLINE void set64_raw(uint8_t* at, uint64_t raw) { store_guest(at, raw); }
WP_GUEST_INLINE void set64(uint8_t* at, uint64_t value) { store_guest(at, static_cast<uint64_t>(__builtin_bswap64(value))); }

// _ram: an address. _ram_at: a register and an offset. _fixed: an address written in the code.
#define WP_GUEST_ACCESS(bits)                                                                                                             \
    WP_GUEST_INLINE uint##bits##_t rd##bits##_ram(uint32_t address) { return get##bits(ram(address)); }                                   \
    WP_GUEST_INLINE void wr##bits##_ram(uint32_t address, uint##bits##_t value) { set##bits(ram(address), value); }                        \
    WP_GUEST_INLINE uint##bits##_t rd##bits##_ram_at(uint32_t base, int32_t offset) { return get##bits(ram_at(base, offset)); }            \
    WP_GUEST_INLINE void wr##bits##_ram_at(uint32_t base, int32_t offset, uint##bits##_t value) { set##bits(ram_at(base, offset), value); } \
    WP_GUEST_INLINE uint##bits##_t rd##bits##_fixed(uint32_t address) { return get##bits(ram_fixed(address)); }                            \
    WP_GUEST_INLINE void wr##bits##_fixed(uint32_t address, uint##bits##_t value) { set##bits(ram_fixed(address), value); }
WP_GUEST_ACCESS(8)
WP_GUEST_ACCESS(16)
WP_GUEST_ACCESS(32)
WP_GUEST_ACCESS(64)
#undef WP_GUEST_ACCESS
#define WP_GUEST_ACCESS(bits)                                                                                                                    \
    WP_GUEST_INLINE uint##bits##_t rd##bits##_raw_ram(uint32_t address) { return get##bits##_raw(ram(address)); }                                 \
    WP_GUEST_INLINE void wr##bits##_raw_ram(uint32_t address, uint##bits##_t raw) { set##bits##_raw(ram(address), raw); }                          \
    WP_GUEST_INLINE uint##bits##_t rd##bits##_raw_ram_at(uint32_t base, int32_t offset) { return get##bits##_raw(ram_at(base, offset)); }          \
    WP_GUEST_INLINE void wr##bits##_raw_ram_at(uint32_t base, int32_t offset, uint##bits##_t raw) { set##bits##_raw(ram_at(base, offset), raw); }  \
    WP_GUEST_INLINE uint##bits##_t rd##bits##_raw_fixed(uint32_t address) { return get##bits##_raw(ram_fixed(address)); }                          \
    WP_GUEST_INLINE void wr##bits##_raw_fixed(uint32_t address, uint##bits##_t raw) { set##bits##_raw(ram_fixed(address), raw); }
WP_GUEST_ACCESS(32)
WP_GUEST_ACCESS(64)
#undef WP_GUEST_ACCESS

// _at: the register may also hold the address of a device or of the locked cache. The pointer is worked out before the check.
#define WP_GUEST_CHECKED(result, rare, usual)                         \
    uint8_t* const at = ram_at(base, offset);                         \
    if (__builtin_expect(slow_address(base), 0)) result rare; else result usual
WP_GUEST_INLINE uint8_t rd8_at(uint32_t base, int32_t offset) { WP_GUEST_CHECKED(return, get8(rare_host(base + offset)), get8(at)); }
WP_GUEST_INLINE uint16_t rd16_at(uint32_t base, int32_t offset) { WP_GUEST_CHECKED(return, mmio::read16(base + offset), get16(at)); }
WP_GUEST_INLINE uint32_t rd32_at(uint32_t base, int32_t offset) { WP_GUEST_CHECKED(return, mmio::read32(base + offset), get32(at)); }
WP_GUEST_INLINE uint32_t rd32_raw_at(uint32_t base, int32_t offset) { WP_GUEST_CHECKED(return, __builtin_bswap32(mmio::read32(base + offset)), get32_raw(at)); }
WP_GUEST_INLINE uint64_t rd64_at(uint32_t base, int32_t offset) { WP_GUEST_CHECKED(return, get64(rare_host(base + offset)), get64(at)); }
WP_GUEST_INLINE void wr8_at(uint32_t base, int32_t offset, uint8_t value) { WP_GUEST_CHECKED(, mmio::write8(base + offset, value), set8(at, value)); }
WP_GUEST_INLINE void wr16_at(uint32_t base, int32_t offset, uint16_t value) { WP_GUEST_CHECKED(, mmio::write16(base + offset, value), set16(at, value)); }
WP_GUEST_INLINE void wr32_at(uint32_t base, int32_t offset, uint32_t value) { WP_GUEST_CHECKED(, mmio::write32(base + offset, value), set32(at, value)); }
WP_GUEST_INLINE void wr32_raw_at(uint32_t base, int32_t offset, uint32_t raw) { WP_GUEST_CHECKED(, mmio::write32(base + offset, __builtin_bswap32(raw)), set32_raw(at, raw)); }
WP_GUEST_INLINE uint64_t rd64_raw_at(uint32_t base, int32_t offset) { WP_GUEST_CHECKED(return, get64_raw(rare_host(base + offset)), get64_raw(at)); }
WP_GUEST_INLINE void wr64_raw_at(uint32_t base, int32_t offset, uint64_t raw) { WP_GUEST_CHECKED(, mmio::write64(base + offset, __builtin_bswap64(raw)), set64_raw(at, raw)); }
WP_GUEST_INLINE void wr64_at(uint32_t base, int32_t offset, uint64_t value) { WP_GUEST_CHECKED(, mmio::write64(base + offset, value), set64(at, value)); }
#undef WP_GUEST_CHECKED

WP_GUEST_INLINE float rdf32_ram(uint32_t address) { return float_of_raw(rd32_raw_ram(address)); }
WP_GUEST_INLINE void wrf32_ram(uint32_t address, float value) { wr32_raw_ram(address, raw_of_float(value)); }
WP_GUEST_INLINE double rdf64_ram(uint32_t address) { return double_of_raw(rd64_raw_ram(address)); }
WP_GUEST_INLINE void wrf64_ram(uint32_t address, double value) { wr64_raw_ram(address, raw_of_double(value)); }
WP_GUEST_INLINE float rdf32_ram_at(uint32_t base, int32_t offset) { return float_of_raw(rd32_raw_ram_at(base, offset)); }
WP_GUEST_INLINE void wrf32_ram_at(uint32_t base, int32_t offset, float value) { wr32_raw_ram_at(base, offset, raw_of_float(value)); }
WP_GUEST_INLINE double rdf64_ram_at(uint32_t base, int32_t offset) { return double_of_raw(rd64_raw_ram_at(base, offset)); }
WP_GUEST_INLINE void wrf64_ram_at(uint32_t base, int32_t offset, double value) { wr64_raw_ram_at(base, offset, raw_of_double(value)); }
WP_GUEST_INLINE float rdf32_fixed(uint32_t address) { return float_of_raw(rd32_raw_fixed(address)); }
WP_GUEST_INLINE void wrf32_fixed(uint32_t address, float value) { wr32_raw_fixed(address, raw_of_float(value)); }
WP_GUEST_INLINE double rdf64_fixed(uint32_t address) { return double_of_raw(rd64_raw_fixed(address)); }
WP_GUEST_INLINE void wrf64_fixed(uint32_t address, double value) { wr64_raw_fixed(address, raw_of_double(value)); }
WP_GUEST_INLINE float rdf32_at(uint32_t base, int32_t offset) { return float_of_raw(rd32_raw_at(base, offset)); }
WP_GUEST_INLINE void wrf32_at(uint32_t base, int32_t offset, float value) { wr32_raw_at(base, offset, raw_of_float(value)); }
WP_GUEST_INLINE double rdf64_at(uint32_t base, int32_t offset) { return double_of_raw(rd64_raw_at(base, offset)); }
WP_GUEST_INLINE void wrf64_at(uint32_t base, int32_t offset, double value) { wr64_raw_at(base, offset, raw_of_double(value)); }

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

// Two floats side by side, as the paired single instructions use them. Written so that the compiler sees one register with
// both: it then copies pairs without converting them and calculates with both halves at once.
typedef uint8_t PairBytes __attribute__((vector_size(8)));
typedef float PairFloats __attribute__((vector_size(8)));
struct FloatPair {
    float first;
    float second;
};
WP_GUEST_INLINE FloatPair rdf32_pair_at(uint32_t base, int32_t offset) {
    const uint8_t* const at = ram_at(base, offset);
    if (__builtin_expect(slow_address(base), 0)) {
        return {rdf32(base + offset), rdf32(base + offset + 4)};
    }
    uint64_t bits;
    load_guest(bits, at);
    PairBytes bytes;
    std::memcpy(&bytes, &bits, sizeof bytes);
    const PairFloats pair = reinterpret_cast<PairFloats>(__builtin_shufflevector(bytes, bytes, 3, 2, 1, 0, 7, 6, 5, 4));
    return {pair[0], pair[1]};
}
WP_GUEST_INLINE void wrf32_pair_at(uint32_t base, int32_t offset, float first, float second) {
    uint8_t* const at = ram_at(base, offset);
    if (__builtin_expect(slow_address(base), 0)) {
        const uint32_t address = base + offset;
        wrf32(address, first);
        wrf32(address == kFifoAddress ? address : address + 4, second);
        return;
    }
    const PairFloats pair{first, second};
    PairBytes bytes = reinterpret_cast<PairBytes>(pair);
    bytes = __builtin_shufflevector(bytes, bytes, 3, 2, 1, 0, 7, 6, 5, 4);
    uint64_t bits;
    std::memcpy(&bits, &bytes, sizeof bits);
    store_guest(at, bits);
}
WP_GUEST_INLINE FloatPair rdf32_pair(uint32_t address) { return rdf32_pair_at(address, 0); }
WP_GUEST_INLINE void wrf32_pair(uint32_t address, float first, float second) { wrf32_pair_at(address, 0, first, second); }
#endif

inline void dcbz(uint32_t address) {
    std::memset(host(address & ~31u), 0, 32);
}

}
