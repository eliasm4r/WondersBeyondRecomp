#include "wp/cpu.h"
#include "wp/threads.h"
#include "wp/written.h"

namespace wp::game {

namespace {

// DCInvalidateRange, DCFlushRange, DCStoreRange and the two that do not wait: a loop over cache lines, which has nothing to
// do here. What it is called with says which memory the graphics chip will find changed.
bool note_range(Cpu& c) {
    if (g_resume_address != 0) {
        return false;
    }
    const uint32_t size = c.r[4];
    if (size == 0) {
        return false;
    }
    written::flushed(c.r[3], size);
    c.r[5] = c.r[3] & 0x1Fu;
    c.r[4] = (size + c.r[5] + 0x1Fu) >> 5;
    c.r[3] += c.r[4] * 0x20u;
    c.ctr = 0;
    return true;
}

}

bool cache_range(Cpu& c);
bool cache_range_and_wait(Cpu& c);

bool cache_range(Cpu& c) {
    return note_range(c);
}

bool cache_range_and_wait(Cpu& c) {
    if (!note_range(c)) {
        return false;
    }
    system_call(c);
    return true;
}

}
