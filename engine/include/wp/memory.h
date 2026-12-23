#pragma once

#include <cstdint>
#include <cstring>

#ifdef WP_3DS
#define WP_COMPACT_MEMORY
#define WP_MEMORY_INLINE [[gnu::always_inline]] inline
#else
#define WP_MEMORY_INLINE inline
#endif

namespace wp {

constexpr uint32_t kAddressMask = 0x1FFFFFFF;
constexpr uint32_t kLockedCacheBase = 0xE0000000;
constexpr uint32_t kLockedCacheSize = 0x4000;
#ifdef WP_COMPACT_MEMORY
constexpr uint32_t kMem2Offset = 0x01800000;
#else
constexpr uint32_t kMem2Offset = 0x10000000;
#endif
constexpr uint32_t kMem2Start = 0x80000000 + kMem2Offset;
#ifdef WP_3DS
constexpr uint32_t kGuestMem1Size = 0x01800000;
constexpr uint32_t kGuestMem2Size = 0x04000000;
constexpr uint32_t kPhysicalSize = kGuestMem1Size + kGuestMem2Size;

[[gnu::always_inline]] constexpr uint32_t offset(uint32_t address) {
    return address & 0x0FFFFFFF;
}

constexpr uint32_t kIoSize = 0x40000;
#else
constexpr uint32_t kPhysicalSize = 0x14000000;

[[gnu::always_inline]] constexpr uint32_t offset(uint32_t address) {
    return address & kAddressMask;
}

constexpr uint32_t kIoSize = 0;
#endif
constexpr size_t kMemorySize = kPhysicalSize + kLockedCacheSize + kIoSize;

extern uint8_t* g_memory;

#ifdef WP_3DS
constexpr uintptr_t kGuestBase = 0x0A000000;
#define WP_GUEST_MEMORY (reinterpret_cast<uint8_t*>(::wp::kGuestBase))
#else
#define WP_GUEST_MEMORY (::wp::g_memory)
#endif

constexpr uint32_t kFifoAddress = 0xCC008000;

namespace mmio {
uint16_t read16(uint32_t address);
uint32_t read32(uint32_t address);
void write8(uint32_t address, uint8_t value);
void write16(uint32_t address, uint16_t value);
void write32(uint32_t address, uint32_t value);
void write64(uint32_t address, uint64_t value);
}

constexpr uint32_t kSlowAddresses = 0xCC000000;

[[gnu::always_inline]] constexpr bool slow_address(uint32_t address) {
    return address >= kSlowAddresses;
}

WP_MEMORY_INLINE uint8_t* host(uint32_t address) {
    if ((address & 0xF0000000) == kLockedCacheBase) {
        return WP_GUEST_MEMORY + kPhysicalSize + (address & (kLockedCacheSize - 1));
    }
#ifdef WP_3DS
    if (address >= kSlowAddresses && address < kLockedCacheBase) {
        return WP_GUEST_MEMORY + kPhysicalSize + kLockedCacheSize + (((address >> 23) & 3) << 16) + (address & 0xFFFF);
    }
#endif
    return WP_GUEST_MEMORY + offset(address);
}

WP_MEMORY_INLINE uint8_t rd8(uint32_t address) {
#ifdef WP_3DS
    if (__builtin_expect(slow_address(address), 0)) {
        return *host(address);
    }
    return WP_GUEST_MEMORY[offset(address)];
#else
    return *host(address);
#endif
}

WP_MEMORY_INLINE uint16_t rd16(uint32_t address) {
    if (__builtin_expect(slow_address(address), 0)) {
        return mmio::read16(address);
    }
    uint16_t value;
    std::memcpy(&value, WP_GUEST_MEMORY + offset(address), sizeof value);
    return __builtin_bswap16(value);
}

WP_MEMORY_INLINE uint32_t rd32(uint32_t address) {
    if (__builtin_expect(slow_address(address), 0)) {
        return mmio::read32(address);
    }
    uint32_t value;
    std::memcpy(&value, WP_GUEST_MEMORY + offset(address), sizeof value);
    return __builtin_bswap32(value);
}

WP_MEMORY_INLINE uint64_t rd64(uint32_t address) {
    uint64_t value;
    std::memcpy(&value, host(address), sizeof value);
    return __builtin_bswap64(value);
}

WP_MEMORY_INLINE uint16_t rd16_reversed(uint32_t address) {
    uint16_t value;
    std::memcpy(&value, host(address), sizeof value);
    return value;
}

WP_MEMORY_INLINE uint32_t rd32_reversed(uint32_t address) {
    uint32_t value;
    std::memcpy(&value, host(address), sizeof value);
    return value;
}

WP_MEMORY_INLINE void wr8(uint32_t address, uint8_t value) {
    if (__builtin_expect(slow_address(address), 0)) {
        mmio::write8(address, value);
        return;
    }
    WP_GUEST_MEMORY[offset(address)] = value;
}

WP_MEMORY_INLINE void wr16(uint32_t address, uint16_t value) {
    if (__builtin_expect(slow_address(address), 0)) {
        mmio::write16(address, value);
        return;
    }
    value = __builtin_bswap16(value);
    std::memcpy(WP_GUEST_MEMORY + offset(address), &value, sizeof value);
}

WP_MEMORY_INLINE void wr32(uint32_t address, uint32_t value) {
    if (__builtin_expect(slow_address(address), 0)) {
        mmio::write32(address, value);
        return;
    }
    value = __builtin_bswap32(value);
    std::memcpy(WP_GUEST_MEMORY + offset(address), &value, sizeof value);
}

WP_MEMORY_INLINE void wr64(uint32_t address, uint64_t value) {
    if (__builtin_expect(slow_address(address), 0)) {
        mmio::write64(address, value);
        return;
    }
    value = __builtin_bswap64(value);
    std::memcpy(WP_GUEST_MEMORY + offset(address), &value, sizeof value);
}

WP_MEMORY_INLINE void wr16_reversed(uint32_t address, uint16_t value) {
    std::memcpy(host(address), &value, sizeof value);
}

WP_MEMORY_INLINE void wr32_reversed(uint32_t address, uint32_t value) {
    std::memcpy(host(address), &value, sizeof value);
}

WP_MEMORY_INLINE float rdf32(uint32_t address) {
    uint32_t bits = rd32(address);
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

WP_MEMORY_INLINE double rdf64(uint32_t address) {
    uint64_t bits = rd64(address);
    double value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

WP_MEMORY_INLINE void wrf32(uint32_t address, float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    wr32(address, bits);
}

WP_MEMORY_INLINE void wrf64(uint32_t address, double value) {
    uint64_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    wr64(address, bits);
}

WP_MEMORY_INLINE uint8_t* cached(uint32_t address) {
#ifdef WP_3DS
    return reinterpret_cast<uint8_t*>(address + (kGuestBase - 0x80000000u));
#else
    return WP_GUEST_MEMORY + offset(address);
#endif
}

template <typename T>
WP_MEMORY_INLINE T ram_load(uint32_t address) {
    T value;
    std::memcpy(&value, cached(address), sizeof value);
    return value;
}

template <typename T>
WP_MEMORY_INLINE void ram_store(uint32_t address, T value) {
    std::memcpy(cached(address), &value, sizeof value);
}

WP_MEMORY_INLINE uint8_t ram_rd8(uint32_t address) { return ram_load<uint8_t>(address); }
WP_MEMORY_INLINE uint16_t ram_rd16(uint32_t address) { return __builtin_bswap16(ram_load<uint16_t>(address)); }
WP_MEMORY_INLINE uint32_t ram_rd32(uint32_t address) { return __builtin_bswap32(ram_load<uint32_t>(address)); }
WP_MEMORY_INLINE void ram_wr8(uint32_t address, uint8_t value) { ram_store(address, value); }
WP_MEMORY_INLINE void ram_wr16(uint32_t address, uint16_t value) { ram_store(address, __builtin_bswap16(value)); }
WP_MEMORY_INLINE void ram_wr32(uint32_t address, uint32_t value) { ram_store(address, __builtin_bswap32(value)); }

WP_MEMORY_INLINE float ram_rdf32(uint32_t address) {
    uint32_t bits = ram_rd32(address);
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

WP_MEMORY_INLINE double ram_rdf64(uint32_t address) {
    uint64_t bits = __builtin_bswap64(ram_load<uint64_t>(address));
    double value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

WP_MEMORY_INLINE void ram_wrf32(uint32_t address, float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    ram_wr32(address, bits);
}

WP_MEMORY_INLINE void ram_wrf64(uint32_t address, double value) {
    uint64_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    ram_store(address, __builtin_bswap64(bits));
}

inline void dcbz(uint32_t address) {
    std::memset(host(address & ~31u), 0, 32);
}

}
