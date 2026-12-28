#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "wp/fast_clock.h"
#include "wp/audio.h"
#include "wp/cpu.h"
#include "wp/dsp.h"
#include "wp/exi.h"
#include "wp/gx.h"
#include "wp/hle_audio.h"
#include "wp/performance_hints.h"
#include "wp/log.h"
#include "wp/hle.h"
#include "wp/ipc.h"
#include "wp/memory.h"
#include "wp/profile.h"
#include "wp/runtime.h"
#include "wp/settings.h"
#include "wp/si.h"
#include "wp/threads.h"
#include "wp/video.h"

namespace wp {

uint32_t g_poll_counter = 1u << 10;

namespace {

constexpr uint32_t kMsrExternalInterrupt = 0x8000;
constexpr uint32_t kInterruptTable = 0x80003040;
constexpr uint32_t kVideoInterrupt = 24;
constexpr uint32_t kTokenInterrupt = 18;
constexpr uint32_t kFinishInterrupt = 19;
constexpr uint32_t kSerialInterrupt = 20;
constexpr uint32_t kVideoInterruptRegisters[] = {0xCC002030, 0xCC002034};
constexpr uint16_t kVideoInterruptEnable = 0x1000;
constexpr uint16_t kVideoInterruptFlag = 0x8000;
constexpr uint32_t kCurrentContext = 0x800000D4;
constexpr uint32_t kExceptionTable = 0x80003000;
constexpr uint32_t kDecrementerException = 8;
constexpr uint32_t kDisplayConfig = 0xCC002002;
constexpr uint16_t kFormatMask = 0x0300;
constexpr uint16_t kFormatPal = 0x0100;
constexpr std::chrono::microseconds kPalPeriod(20000);
constexpr std::chrono::microseconds kNtscPeriod(16683);

using Clock = wp::FastClock;
constexpr uint32_t kCurrentThread = 0x800000E4;
std::atomic<int64_t> g_idle_nanoseconds{0};
int64_t g_idle_total = 0;

std::atomic<uint32_t> g_retrace_speed{1};

std::chrono::microseconds retrace_period() {
    return ((rd16(kDisplayConfig) & kFormatMask) == kFormatPal ? kPalPeriod : kNtscPeriod) / g_retrace_speed.load(std::memory_order_relaxed);
}

Clock::time_point g_next_retrace = Clock::now() + kPalPeriod;
constexpr std::chrono::microseconds kDeviceInterval(500);
Clock::time_point g_next_device_update{};
bool g_in_interrupt = false;

// The registers of interrupted code, kept and put back around an interrupt. Of the 1024 special registers only those the
// game or the engine ever touch are kept: the rest never changes, and copying them took longer than most interrupts.
class KeptCpu {
public:
    explicit KeptCpu(const Cpu& c) {
        std::memcpy(m_registers, &c, sizeof m_registers);
        uint32_t* to = m_special;
        for (const Range& range : kUsed) {
            std::memcpy(to, c.spr + range.first, range.count * sizeof *to);
            to += range.count;
        }
    }

    void put_back(Cpu& c) const {
        std::memcpy(static_cast<void*>(&c), m_registers, sizeof m_registers);
        const uint32_t* from = m_special;
        for (const Range& range : kUsed) {
            std::memcpy(c.spr + range.first, from, range.count * sizeof *from);
            from += range.count;
        }
    }

private:
    struct Range {
        uint32_t first;
        uint32_t count;
    };
    static constexpr Range kUsed[] = {{0, 32}, {272, 16}, {528, 16}, {560, 16}, {912, 12}, {936, 24}, {1008, 12}};
    static constexpr uint32_t kUsedCount = 32 + 16 + 16 + 16 + 12 + 24 + 12;
    alignas(16) uint8_t m_registers[offsetof(Cpu, spr)];
    uint32_t m_special[kUsedCount];
};

bool arm_video_interrupt() {
    bool armed = false;
    for (uint32_t address : kVideoInterruptRegisters) {
        uint16_t value = rd16(address);
        if (value & kVideoInterruptEnable) {
            wr16(address, value | kVideoInterruptFlag);
            armed = true;
        }
    }
    return armed;
}

void leave_interrupt() {
    g_in_interrupt = false;
#ifdef WP_CONSOLE_TUNING
    // The thread an interrupt woke must take a timer that came due meanwhile before it goes on.
    if (decrementer_imminent()) {
        g_poll_counter = 1;
    }
#endif
}

void deliver_decrementer(Cpu& c) {
    decrementer_fired();
    static const bool log_interrupts = std::getenv("WP_LOG_IRQ") != nullptr;
    if (log_interrupts) {
        std::fprintf(stderr, "IRQ decrementer at tick %llu", static_cast<unsigned long long>(time_base()));
        std::fputc(10, stderr);
    }
    uint32_t handler = rd32(kExceptionTable + 4 * kDecrementerException);
    uint32_t context = rd32(kCurrentContext);
    if (handler == 0 || context == 0) {
        return;
    }
    const KeptCpu interrupted(c);
    const uint32_t link = c.lr;
    const uint32_t state = c.msr;
#ifdef WP_TRACE
    size_t trace_depth = g_call_depth;
#endif
    std::jmp_buf point;
    c.r[3] = context;
    save_context(c, &point);
    enter_exception_context(context);
#if defined(_WIN32) || defined(__SWITCH__)
    if (setjmp(point) == 0) {
#else
    if (_setjmp(point) == 0) {
#endif
        interrupted.put_back(c);
        c.spr[26] = link;
        c.spr[27] = state;
        c.msr &= ~kMsrExternalInterrupt;
        c.r[3] = kDecrementerException;
        c.r[4] = context;
        g_in_interrupt = true;
        call(c, handler);
    }
    forget_saved_context(context, &point);
    interrupted.put_back(c);
#ifdef WP_TRACE
    g_call_depth = trace_depth;
#endif
    leave_interrupt();
}

void deliver_external_interrupt(Cpu& c, uint32_t index) {
    uint32_t handler = rd32(kInterruptTable + 4 * index);
    if (handler == 0) {
        return;
    }
    const KeptCpu saved(c);
    g_in_interrupt = true;
    c.msr &= ~kMsrExternalInterrupt;
    c.r[3] = index;
    c.r[4] = rd32(kCurrentContext);
    call(c, handler);
    saved.put_back(c);
    leave_interrupt();
    c.r[3] = 0;
    static const uint32_t select_thread = symbol_address("OSSelectThread");
    call(c, select_thread);
    saved.put_back(c);
}

void deliver_callback(Cpu& c, uint32_t function) {
    if (function == 0) {
        return;
    }
    const KeptCpu saved(c);
    bool was_in_interrupt = g_in_interrupt;
    g_in_interrupt = true;
    c.msr &= ~kMsrExternalInterrupt;
    call(c, function);
    saved.put_back(c);
    g_in_interrupt = was_in_interrupt;
    if (!was_in_interrupt) {
        leave_interrupt();
        c.r[3] = 0;
        static const uint32_t select_thread = symbol_address("OSSelectThread");
        call(c, select_thread);
        saved.put_back(c);
    }
}

void deliver_video_interrupt(Cpu& c) {
    uint32_t handler = rd32(kInterruptTable + 4 * kVideoInterrupt);
    if (handler == 0 || !arm_video_interrupt()) {
        return;
    }
    const KeptCpu saved(c);
    g_in_interrupt = true;
    c.msr &= ~kMsrExternalInterrupt;
    c.r[3] = kVideoInterrupt;
    c.r[4] = rd32(kCurrentContext);
    call(c, handler);
    saved.put_back(c);
    video::present();
    leave_interrupt();
    c.r[3] = 0;
    static const uint32_t select_thread = symbol_address("OSSelectThread");
    call(c, select_thread);
    saved.put_back(c);
}

}

double idle_share() {
    static Clock::time_point previous = Clock::now();
    Clock::time_point now = Clock::now();
    double elapsed = std::chrono::duration<double, std::nano>(now - previous).count();
    previous = now;
    double idle = static_cast<double>(g_idle_nanoseconds.exchange(0));
    return elapsed > 0.0 ? std::min(1.0, idle / elapsed) : -1.0;
}

void set_retrace_speed(uint32_t speed) {
    g_retrace_speed = std::max(1u, speed);
}

void interrupt_left() {
    leave_interrupt();
}

void run_interrupt_callback(Cpu& c, uint32_t function) {
    deliver_callback(c, function);
}

void poll_interrupts(Cpu& c) {
#ifdef WP_MEMORY_REGISTER
    if (g_memory_register != g_memory) [[unlikely]] {
        fatal_error("the register with the address of the game's memory was overwritten");
    }
#endif
    static const uint32_t interval = [] {
        const char* setting = std::getenv("WP_POLL_INTERVAL");
        uint32_t value = setting ? static_cast<uint32_t>(std::strtoul(setting, nullptr, 10)) : 0;
        return value ? value : 1u << 10;
    }();
    // Interrupts are masked and a decrementer is about to fire: look again at the very next poll site.
    static uint32_t quick_polls = 0;
    constexpr uint32_t kMaxQuickPolls = 4096;
    bool masked = g_in_interrupt || !(c.msr & kMsrExternalInterrupt);
#ifdef WP_CONSOLE_TUNING
    // Inside an interrupt nothing can be delivered until it returns, and leave_interrupt then looks again.
    bool waiting = masked && !g_in_interrupt;
#else
    bool waiting = masked;
#endif
    if (waiting && quick_polls < kMaxQuickPolls && decrementer_imminent()) {
        quick_polls++;
        g_poll_counter = 1;
        return;
    }
    g_poll_counter = interval;
#if defined(WP_CONSOLE_TUNING) && !defined(__SWITCH2__)
    // The game comes by every few microseconds, and nothing below has to be looked at that often. What another thread raises
    // and a decrementer that is due are still noticed at once; while the game idles, all of it is done to find out how long
    // to sleep.
    static const bool looks_often = std::getenv("WP_POLL_OFTEN") != nullptr;
    if (!masked && !looks_often && rd32(kCurrentThread) != 0) {
        constexpr std::chrono::microseconds kLook(50); // Less than the time a decrementer is known to be near.
        static Clock::time_point look{};
        const Clock::time_point now = Clock::now();
        if (now < look && look - now <= kLook && !gx::interrupt_waiting()) {
            const DecrementerState decrementer = decrementer_state();
            if (!decrementer.due) {
                quick_polls = 0;
                if (decrementer.imminent) {
                    g_poll_counter = 1;
                }
                return;
            }
        }
        look = now + kLook;
    }
#endif
    audio::update();
    dsp::update();
    {
        Clock::time_point checked = Clock::now();
        if (checked >= g_next_device_update) {
            g_next_device_update = checked + kDeviceInterval;
            log::watch_modules();
            ipc::update();
        }
    }
    if (masked) {
        gx::process_soon();
        return;
    }
    // Only an unmasked poll renews the allowance: a long masked wait that times the sample counter must see it advance.
    quick_polls = 0;
    if (decrementer_due() && !gx::frame_owed()) {
        deliver_decrementer(c);
    }
    hle_audio::run_due_frames(c);
    if (ipc::interrupt_pending()) {
        deliver_external_interrupt(c, ipc::kInterrupt);
    }
    for (int delivered = 0; delivered < 3; delivered++) {
        uint32_t index = dsp::pending_interrupt();
        if (index == 0) {
            break;
        }
        deliver_external_interrupt(c, index);
    }
    bool finished = gx::take_finish_interrupt();
    if (gx::take_token_interrupt()) {
        deliver_external_interrupt(c, kTokenInterrupt);
    }
    if (finished) {
        deliver_external_interrupt(c, kFinishInterrupt);
    }
    for (int delivered = 0; delivered < 3; delivered++) {
        uint32_t index = exi::pending_interrupt();
        if (index == 0) {
            break;
        }
        deliver_external_interrupt(c, index);
    }
    if (si::interrupt_pending()) {
        deliver_external_interrupt(c, kSerialInterrupt);
    }
    Clock::time_point now = Clock::now();
    static Clock::time_point previous_poll = now;
    static bool previous_idle = false;
    bool idle = rd32(kCurrentThread) == 0;
    if (idle) {
        gx::process();
    } else {
        gx::process_soon();
    }
    if (idle && previous_idle) {
        int64_t rested = std::chrono::duration_cast<std::chrono::nanoseconds>(now - previous_poll).count();
        g_idle_nanoseconds += rested;
        g_idle_total += rested;
    }
    bool resting = idle && previous_idle;
    previous_poll = now;
    previous_idle = idle;
    if (now < g_next_retrace) {
        if (decrementer_imminent()) {
            g_poll_counter = 1;
            return;
        }
        static const settings::LiveFlag sleeps("system.idle_sleep", "WP_IDLE_SLEEP");
#ifdef __ANDROID__
        constexpr bool kSleepsWhenIdle = false;
#else
        constexpr bool kSleepsWhenIdle = true;
#endif
        if (resting && kSleepsWhenIdle && sleeps()) {
#ifdef __SWITCH2__
            // Measured on the console: of 262,856 sleeps in 12 minutes none ended more than 15 microseconds late.
            constexpr std::chrono::microseconds kSpin(40);
#elif defined(__SWITCH__)
            // The same system; the slower processor needs a little longer to wake up. Not measured yet: see the "idle" lines.
            constexpr std::chrono::microseconds kSpin(80);
#else
            constexpr std::chrono::microseconds kSpin(100);
#endif
            constexpr std::chrono::microseconds kLongestSleep(1000);
            auto ipc_wait = ipc::idle_wait();
            if (ipc_wait <= kSpin) {
                ipc::update();
                g_next_device_update = now + kDeviceInterval;
                if (ipc::interrupt_pending()) {
                    g_poll_counter = 1;
                    return;
                }
                ipc_wait = ipc::idle_wait();
            }
            auto wait = std::min({std::chrono::duration_cast<std::chrono::microseconds>(g_next_retrace - now), decrementer_wait(), dsp::idle_wait(), ipc_wait, kLongestSleep + kSpin}) - kSpin;
            if (wait.count() > 0) {
#if defined(WP_SWITCH2_SAMPLER) || defined(WP_SWITCH_PERF_DIAGNOSTICS)
                // How late the console wakes this thread: decides how long watching has to be.
                static uint32_t sleeps = 0, late_50 = 0, late_100 = 0, late_200 = 0;
                static int64_t asked = 0, longest = 0;
                static Clock::time_point reported = now;
                Clock::time_point before = Clock::now();
                gx::wait_for_interrupt(wait);
                Clock::time_point after = Clock::now();
                int64_t late = std::chrono::duration_cast<std::chrono::microseconds>(after - before - wait).count();
                sleeps++;
                asked += wait.count();
                longest = std::max(longest, late);
                late_50 += late > 50;
                late_100 += late > 100;
                late_200 += late > 200;
                if (after - reported >= std::chrono::seconds(5)) {
                    log::write("idle", "%u sleeps of %.0f us on average, late by over 50 us %u times, 100 us %u, 200 us %u, at most %lld us", sleeps,
                               static_cast<double>(asked) / sleeps, late_50, late_100, late_200, static_cast<long long>(longest));
                    sleeps = late_50 = late_100 = late_200 = 0;
                    asked = longest = 0;
                    reported = after;
                }
#else
                gx::wait_for_interrupt(wait);
#endif
                g_poll_counter = 1;
            }
        }
        return;
    }
    std::chrono::microseconds period = retrace_period();
    g_next_retrace += period;
    if (g_next_retrace < now) {
        g_next_retrace = now + period;
    }
    si::poll();
    performance_hints::retrace_done(g_idle_total);
    deliver_video_interrupt(c);
    if (decrementer_imminent()) {
        g_poll_counter = 1;
    }
}

}
