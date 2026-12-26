#include "wp/written.h"

#include <cstdlib>

#include "wp/log.h"

namespace wp::written {

std::atomic<uint32_t> g_pages[kPages];
std::atomic<bool> g_flushes_seen{false};

namespace {

// WP_WATCH_WRITES=0 compares all memory for every picture as before, 2 compares it as well and reports what was missed.
const int g_mode = [] {
    const char* text = std::getenv("WP_WATCH_WRITES");
    return text ? std::atoi(text) : 1;
}();

}

void mark(uint32_t address, uint32_t size) {
    const uint32_t start = address & kAddressMask;
    if (size == 0 || start >= kPhysicalSize) {
        return;
    }
    const uint32_t last = (size - 1 < kPhysicalSize - 1 - start ? start + size - 1 : kPhysicalSize - 1) >> kPageBits;
    for (uint32_t page = start >> kPageBits; page <= last; page++) {
        g_pages[page].fetch_add(1, std::memory_order_relaxed);
    }
}

void flushed(uint32_t address, uint32_t size) {
    mark(address, size);
    if (!g_flushes_seen.load(std::memory_order_relaxed)) {
        g_flushes_seen.store(true, std::memory_order_relaxed);
    }
}

bool known() {
#ifdef __SWITCH2__
    return false; // Fast enough without, and not tried there yet.
#else
    return g_mode != 0 && g_flushes_seen.load(std::memory_order_relaxed);
#endif
}

bool recheck(uint64_t frame, uint64_t salt) {
    return g_mode == 2 || (frame + salt) % kRecheckFrames == 0;
}

void missed(const char* what, uint32_t address) {
    static std::atomic<uint32_t> count{0};
    const uint32_t number = count.fetch_add(1, std::memory_order_relaxed) + 1;
    if (number <= 40 || number % 1000 == 0) {
        log::write("video", "written without a flush (%u so far): %s at %08x, compared for every picture from now on", number, what, address);
    }
}

}
