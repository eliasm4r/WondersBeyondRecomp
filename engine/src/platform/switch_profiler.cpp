// Diagnostic only: samples where the game and graphics threads are, from a third thread. With
// WP_SWITCH_PROFILE_BOOST it also switches the system's CPU boost on and off. tools/switch_profile.py reads the samples.
#include "wp/switch_profiler.h"

#include <switch.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <thread>
#include <vector>

#include "wp/log.h"

namespace wp::switch_profiler {

namespace {

constexpr int kThreads = 2;
#ifdef __SWITCH2__
constexpr u64 kCores = 6;
constexpr size_t kMostBytes = size_t{20} << 20; // About 18 minutes of play.
#else
constexpr u64 kCores = 4;
#endif
constexpr const char* kNames[kThreads] = {"game", "graphics"};
constexpr uint32_t kFrames = 10;
constexpr s64 kSamplePeriodNs = 4'000'000;
constexpr u64 kFlushMs = 10'000;
constexpr u64 kCoreReportMs = 5'000;
#ifdef WP_SWITCH_PROFILE_BOOST
constexpr u64 kBoostPhaseMs = 30'000;
#endif

struct Sample {
    uint32_t ms;
    uint8_t thread;
    uint8_t boosted;
    uint8_t frames;
    uint8_t reserved;
    int32_t at[kFrames]; // Offsets from wp_switch_profiler_anchor(): the program is loaded at a random address.
};
static_assert(sizeof(Sample) == 48);

std::atomic<Handle> g_handles[kThreads];
std::atomic<bool> g_started{false};
std::atomic<bool> g_wanted{false};

u64 now_ms() {
    return armTicksToNs(armGetSystemTick()) / 1'000'000;
}

// The CPU clock from a chain of dependent additions, one cycle each. The best of a few tries drops preempted ones.
double measured_mhz() {
    constexpr u64 kLoops = 40'000;
    u64 best = UINT64_MAX;
    for (int attempt = 0; attempt < 5; attempt++) {
        u64 loops = kLoops;
        u64 value = 0;
        u64 start = armGetSystemTick();
        asm volatile("1:\n"
                     ".rept 16\n"
                     "add %[value], %[value], #1\n"
                     ".endr\n"
                     "subs %[loops], %[loops], #1\n"
                     "b.ne 1b\n"
                     : [value] "+r"(value), [loops] "+r"(loops)
                     :
                     : "cc");
        best = std::min(best, armGetSystemTick() - start);
    }
    return static_cast<double>(kLoops * 16) * 1000.0 / static_cast<double>(armTicksToNs(best));
}

// Follows the frame pointers only inside the mapped region that holds the first one.
uint32_t walk(const ThreadContext& context, int32_t* at) {
    const u64 base = reinterpret_cast<u64>(&wp_switch_profiler_anchor);
    uint32_t count = 0;
    at[count++] = static_cast<int32_t>(context.pc.x - base);
    at[count++] = static_cast<int32_t>(context.lr - base);
    MemoryInfo region{};
    u32 page = 0;
    u64 frame = context.fp;
    if ((frame & 7) != 0 || frame == 0 || R_FAILED(svcQueryMemory(&region, &page, frame)) || !(region.perm & Perm_R)) {
        return count;
    }
    const u64 end = region.addr + region.size;
    while (count < kFrames && frame >= region.addr && frame + 16 <= end) {
        const u64* record = reinterpret_cast<const u64*>(frame);
        u64 next = record[0];
        at[count++] = static_cast<int32_t>(record[1] - base);
        if (next <= frame || (next & 7) != 0) {
            break;
        }
        frame = next;
    }
    return count;
}

u64 core_ticks(Handle thread, u64 core) {
    u64 ticks = 0;
    if (R_FAILED(svcGetInfo(&ticks, InfoType_ThreadTickCount, thread, core))) {
        svcGetInfo(&ticks, InfoType_ThreadTickCountDeprecated, thread, core);
    }
    return ticks;
}

void run() {
    Result priority = svcSetThreadPriority(CUR_THREAD_HANDLE, 0x2C);
#ifdef __SWITCH2__
    // Calling a function the loader does not allow would end the program.
    if (!envIsSyscallHinted(0x32) || !envIsSyscallHinted(0x33)) {
        log::write("sampler", "not allowed on this console: pausing threads %d, reading them %d", envIsSyscallHinted(0x32), envIsSyscallHinted(0x33));
        return;
    }
    while (!g_wanted.load()) {
        svcSleepThread(500'000'000);
    }
    std::remove(WP_SWITCH_PROFILE_SAMPLES ".previous");
    std::rename(WP_SWITCH_PROFILE_SAMPLES, WP_SWITCH_PROFILE_SAMPLES ".previous");
    size_t written = 0;
    u32 turn = 0;
#endif
    std::FILE* file = std::fopen(WP_SWITCH_PROFILE_SAMPLES, "wb");
    if (file) {
        std::fwrite("WPSAMP1\n", 1, 8, file);
    }
    log::write("sampler", "samples in %s: file=%d priority result=0x%x", WP_SWITCH_PROFILE_SAMPLES, file != nullptr, priority);
    std::vector<Sample> samples;
    samples.reserve(1 << 14);
    const u64 origin = now_ms();
    u64 flushed = origin;
    u64 reported = origin;
#ifdef WP_SWITCH_PROFILE_BOOST
    u64 phase_start = origin;
#endif
    bool boosted = false;
    bool described[kThreads] = {};
    u64 cores[kThreads][kCores] = {};
    u32 failures = 0;
    log::write("sampler", "boost=0 measured CPU %.0f MHz", measured_mhz());
    static ThreadContext context;
    for (;;) {
        svcSleepThread(kSamplePeriodNs);
        const u64 now = now_ms();
#ifdef __SWITCH2__
        const bool sampling = file && g_wanted.load(std::memory_order_relaxed) && written < kMostBytes;
        turn++;
#endif
        for (int i = 0; i < kThreads; i++) {
            Handle thread = g_handles[i].load();
            if (!thread) {
                continue;
            }
#ifdef __SWITCH2__
            // The game thread matters most here: half as many samples of the graphics thread.
            if (!sampling || (i == 1 && turn % 2 != 0)) {
                continue;
            }
#endif
            Sample sample{};
            // Nothing between pausing and resuming may take a lock the paused thread could hold.
            Result result = svcSetThreadActivity(thread, ThreadActivity_Paused);
            if (R_SUCCEEDED(result)) {
                result = svcGetThreadContext3(&context, thread);
                if (R_SUCCEEDED(result)) {
                    sample.frames = static_cast<uint8_t>(walk(context, sample.at));
                }
                svcSetThreadActivity(thread, ThreadActivity_Runnable);
            }
            if (R_FAILED(result)) {
                if (failures++ == 0) {
                    log::write("sampler", "cannot sample the %s thread: result=0x%x", kNames[i], result);
                }
                continue;
            }
            sample.ms = static_cast<uint32_t>(now - origin);
            sample.thread = static_cast<uint8_t>(i);
            sample.boosted = boosted;
            samples.push_back(sample);
            if (!described[i]) {
                described[i] = true;
                s32 preferred = 0;
                s32 thread_priority = 0;
                u64 mask = 0;
                svcGetThreadCoreMask(&preferred, &mask, thread);
                svcGetThreadPriority(&thread_priority, thread);
                log::write("sampler", "%s thread: preferred core %d, core mask 0x%llx, priority 0x%x", kNames[i], preferred,
                           static_cast<unsigned long long>(mask), thread_priority);
            }
        }
        if (now - reported >= kCoreReportMs) {
            for (int i = 0; i < kThreads; i++) {
                Handle thread = g_handles[i].load();
                if (!thread) {
                    continue;
                }
                double share[6] = {};
                for (u64 core = 0; core < kCores; core++) {
                    u64 ticks = core_ticks(thread, core);
                    share[core] = static_cast<double>(armTicksToNs(ticks - cores[i][core])) / 1e4 / static_cast<double>(now - reported);
                    cores[i][core] = ticks;
                }
                log::write("sampler", "%s thread by core: %.0f%% %.0f%% %.0f%% %.0f%% %.0f%% %.0f%% boost=%d", kNames[i], share[0], share[1], share[2], share[3],
                           share[4], share[5], boosted);
            }
            reported = now;
        }
#ifdef WP_SWITCH_PROFILE_BOOST
        if (now - phase_start >= kBoostPhaseMs) {
            phase_start = now;
            boosted = !boosted;
            Result result = appletSetCpuBoostMode(boosted ? ApmCpuBoostMode_FastLoad : ApmCpuBoostMode_Normal);
            svcSleepThread(50'000'000);
            log::write("sampler", "boost=%d result=0x%x measured CPU %.0f MHz", boosted, result, measured_mhz());
        }
#endif
        if (now - flushed >= kFlushMs) {
            flushed = now;
            if (file) {
                std::fwrite(samples.data(), sizeof(Sample), samples.size(), file);
                std::fflush(file);
#ifdef __SWITCH2__
                written += samples.size() * sizeof(Sample);
                if (!samples.empty()) {
                    log::write("sampler", "%zu samples written, %zu KB in all, %u failed", samples.size(), written >> 10, failures);
                }
#endif
            }
            samples.clear();
        }
    }
}

}

extern "C" __attribute__((noinline, used)) void wp_switch_profiler_anchor() {
    asm volatile("");
}

void watch_current_thread(int which) {
    g_handles[which] = threadGetCurHandle();
    if (!g_started.exchange(true)) {
        std::thread(run).detach();
    }
}

void set_wanted(bool wanted) {
    g_wanted = wanted;
}

void stop_boost() {
    appletSetCpuBoostMode(ApmCpuBoostMode_Normal);
}

}
