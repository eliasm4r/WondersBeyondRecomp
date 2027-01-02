#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

#include "wp/memory.h"

/// Which memory the game has written to, as far as the graphics chip is concerned. The Wii's graphics chip reads past the
/// processor's cache, so the game has to flush whatever it writes for it, and everything else that writes to memory (the
/// disc, copies of the picture, the locked cache) goes through this program. Whoever keeps something made from memory asks
/// for the state of that memory instead of reading all of it again for every picture.
namespace wp::written {

constexpr uint32_t kPageBits = 12;
constexpr uint32_t kPages = kPhysicalSize >> kPageBits;
/// Memory that is said to be unchanged is still read once in so many pictures, in case something was written unannounced.
constexpr uint32_t kRecheckFrames = 32;

extern std::atomic<uint32_t> g_pages[kPages];
extern std::atomic<bool> g_flushes_seen;

/// Call after writing.
void mark(uint32_t address, uint32_t size);

/// The game flushes something, or is about to have it written by a device.
void flushed(uint32_t address, uint32_t size);

/// False as long as the game's flushes do not arrive here: then nothing is known and memory has to be compared.
bool known();

/// Changes whenever something in the range has been written. Ask before reading the memory.
inline uint64_t state(const uint8_t* data, size_t size) {
    const size_t offset = static_cast<size_t>(data - g_memory);
    if (size == 0 || offset >= kPhysicalSize) {
        return 0;
    }
    const size_t last = (offset + size - 1 < kPhysicalSize ? offset + size - 1 : kPhysicalSize - 1) >> kPageBits;
    uint64_t sum = 0;
    for (size_t page = offset >> kPageBits; page <= last; page++) {
        sum += g_pages[page].load(std::memory_order_relaxed);
    }
    return sum;
}

/// Whether it is this range's turn to be read although nothing was reported.
bool recheck(uint64_t frame, uint64_t salt);

/// A recheck found other bytes than expected.
void missed(const char* what, uint32_t address);

}
