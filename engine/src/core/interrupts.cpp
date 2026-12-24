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
#ifdef WP_3DS
constexpr std::chrono::microseconds kDeviceInterval(2000);
#else
constexpr std::chrono::microseconds kDeviceInterval(500);
#endif
Clock::time_point g_next_device_update{};
bool g_in_interrupt = false;

class SavedCpu {
public:
    explicit SavedCpu(const Cpu& c) {
        std::memcpy(registers_, &c, sizeof registers_);
        std::memcpy(quantizers_, &c.spr[kSprGqr0], sizeof quantizers_);
    }

    void restore(Cpu& c) const {
        std::memcpy(&c, registers_, sizeof registers_);
        std::memcpy(&c.spr[kSprGqr0], quantizers_, sizeof quantizers_);
    }

private:
    alignas(8) uint8_t registers_[offsetof(Cpu, spr)];
    uint32_t quantizers_[8];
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
    const SavedCpu interrupted(c);
    const uint32_t link = c.lr;
    const uint32_t state = c.msr;
#ifdef WP_TRACE
    size_t trace_depth = g_call_depth;
#endif
    std::jmp_buf point;
    c.r[3] = context;
    save_context(c, &point);
    enter_exception_context(context);
#ifdef _WIN32
    if (setjmp(point) == 0) {
#else
    if (WP_SETJMP(point) == 0) {
#endif
        interrupted.restore(c);
        c.spr[26] = link;
        c.spr[27] = state;
        c.msr &= ~kMsrExternalInterrupt;
        c.r[3] = kDecrementerException;
        c.r[4] = context;
        g_in_interrupt = true;
        call(c, handler);
    }
    forget_saved_context(context, &point);
    interrupted.restore(c);
#ifdef WP_TRACE
    g_call_depth = trace_depth;
#endif
    g_in_interrupt = false;
}

void deliver_external_interrupt(Cpu& c, uint32_t index) {
    uint32_t handler = rd32(kInterruptTable + 4 * index);
    if (handler == 0) {
        return;
    }
    const SavedCpu saved(c);
    g_in_interrupt = true;
    c.msr &= ~kMsrExternalInterrupt;
    c.r[3] = index;
    c.r[4] = rd32(kCurrentContext);
    call(c, handler);
    saved.restore(c);
    g_in_interrupt = false;
    c.r[3] = 0;
    static const uint32_t select_thread = symbol_address("OSSelectThread");
    call(c, select_thread);
    saved.restore(c);
}

void deliver_callback(Cpu& c, uint32_t function) {
    if (function == 0) {
        return;
    }
    const SavedCpu saved(c);
    bool was_in_interrupt = g_in_interrupt;
    g_in_interrupt = true;
    c.msr &= ~kMsrExternalInterrupt;
    call(c, function);
    saved.restore(c);
    g_in_interrupt = was_in_interrupt;
    if (!was_in_interrupt) {
        c.r[3] = 0;
        static const uint32_t select_thread = symbol_address("OSSelectThread");
        call(c, select_thread);
        saved.restore(c);
    }
}

void deliver_video_interrupt(Cpu& c) {
    uint32_t handler = rd32(kInterruptTable + 4 * kVideoInterrupt);
    if (handler == 0 || !arm_video_interrupt()) {
        return;
    }
    const SavedCpu saved(c);
    g_in_interrupt = true;
    c.msr &= ~kMsrExternalInterrupt;
    c.r[3] = kVideoInterrupt;
    c.r[4] = rd32(kCurrentContext);
    call(c, handler);
    saved.restore(c);
    video::present();
    g_in_interrupt = false;
    c.r[3] = 0;
    static const uint32_t select_thread = symbol_address("OSSelectThread");
    call(c, select_thread);
    saved.restore(c);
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
    g_retrace_speed = std::max<uint32_t>(1, speed);
}

void interrupt_left() {
    g_in_interrupt = false;
}

void run_interrupt_callback(Cpu& c, uint32_t function) {
    deliver_callback(c, function);
}

void poll_interrupts(Cpu& c) {
    static const uint32_t interval = [] {
        const char* setting = std::getenv("WP_POLL_INTERVAL");
        uint32_t value = setting ? static_cast<uint32_t>(std::strtoul(setting, nullptr, 10)) : 0;
        return value ? value : 1u << 10;
    }();
    // Interrupts are masked and a decrementer is about to fire: look again at the very next poll site.
    static uint32_t quick_polls = 0;
    constexpr uint32_t kMaxQuickPolls = 4096;
    bool masked = g_in_interrupt || !(c.msr & kMsrExternalInterrupt);
    if (masked && quick_polls < kMaxQuickPolls && decrementer_imminent()) {
        quick_polls++;
#ifdef WP_3DS
        g_poll_counter = 64;
#else
        g_poll_counter = 1;
#endif
        return;
    }
    g_poll_counter = interval;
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
        gx::process();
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
    gx::process();
    Clock::time_point now = Clock::now();
    static Clock::time_point previous_poll = now;
    static bool previous_idle = false;
    bool idle = rd32(kCurrentThread) == 0;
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
            constexpr std::chrono::microseconds kSpin(100);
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
                gx::wait_for_interrupt(wait);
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
