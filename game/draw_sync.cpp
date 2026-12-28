#include <chrono>

#include "wp/cpu.h"
#include "wp/gx.h"
#include "wp/log.h"
#include "wp/memory.h"
#include "wp/threads.h"

namespace wp::game {

// The game marks the end of every picture for the graphics chip and keeps a list of the marks on the way, with room for two.
// It does not look whether there is room: a Wii's graphics chip is never that late. Here it can be, when shaders have to be made,
// and a third entry would be written to address 0 and break the list. So this waits until there is room.
bool add_draw_mark(Cpu& c) {
    constexpr uint32_t kCapacity = 0x18;
    constexpr uint32_t kCount = 0x1E;
    constexpr uint32_t kInterruptsEnabled = 0x8000;
    constexpr std::chrono::seconds kLongest(5);
    const uint32_t list = c.r[3];
    if (g_resume_address != 0 || !(c.msr & kInterruptsEnabled) || rd16(list + kCount) < rd32(list + kCapacity)) {
        return false;
    }
    const auto start = std::chrono::steady_clock::now();
    do {
        gx::process();
        gx::wait_for_interrupt(std::chrono::microseconds(200));
        poll_interrupts(c);
    } while (rd16(list + kCount) >= rd32(list + kCapacity) && std::chrono::steady_clock::now() - start < kLongest);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    log::write("frame", "waited %.1f ms for the graphics chip, two pictures were on the way", ms);
    return false;
}

}
