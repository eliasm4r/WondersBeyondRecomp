#include "wp/fast_clock.h"
#include "wp/cpu.h"
#include "wp/profile.h"

#ifndef WP_TRACE
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__ANDROID__)
#include <unwind.h>
#elif defined(__SWITCH__)
// libnx does not provide execinfo; guest call tracing can still use WP_TRACE.
#else
#include <execinfo.h>
#endif
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <iterator>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include "wp/function_table.h"
#include "wp/modules.h"
#include "wp/watch.h"
#include "wp/written.h"
#include "wp/runtime.h"

namespace wp {

uint8_t* g_memory = nullptr;
Cpu g_state{};

namespace {

constexpr uint64_t kTimeBaseHz = 60750000;
constexpr uint64_t kDecrementerWindow = kTimeBaseHz / 10000; // How long before it is due a decrementer counts as near.
constexpr size_t kReportedFrames = 24;

void dump_memory() {
    const char* path = std::getenv("WP_DUMP");
    if (!path) {
        return;
    }
    std::FILE* file = std::fopen(path, "wb");
    if (file) {
        std::fwrite(g_memory, 1, kMemorySize, file);
        std::fclose(file);
    }
}

[[noreturn]] void fail(const char* format, ...) {
    va_list arguments;
    va_start(arguments, format);
    std::vfprintf(stderr, format, arguments);
    va_end(arguments);
    std::fputc('\n', stderr);
    print_call_stack();
    dump_memory();
    std::abort();
}

}

const char* find_name(uint32_t address) {
    const NameEntry* end = g_name_table + g_name_count;
    const NameEntry* it = std::lower_bound(
        g_name_table, end, address,
        [](const NameEntry& entry, uint32_t value) { return entry.address < value; });
    return it != end && it->address == address ? it->name : "";
}

#ifdef WP_TRACE
uint32_t g_main_stack[kCallStackSize];
uint32_t* g_call_stack = g_main_stack;
volatile size_t g_call_depth = 0;

void print_call_stack() {
    size_t depth = g_call_depth;
    std::fprintf(stderr, "call stack depth %zu (innermost first):", depth);
    for (size_t i = 0; i < kReportedFrames && i < depth; i++) {
        size_t index = depth - 1 - i;
        if (index < kCallStackSize) {
            uint32_t address = g_call_stack[index];
            const char* name = find_name(address);
            std::fprintf(stderr, " %08x%s%s%s", address, *name ? "(" : "", name, *name ? ")" : "");
        }
    }
    std::fputc('\n', stderr);
}

namespace {
std::map<uint32_t, uint32_t> g_profile;
std::atomic<bool> g_sampling{false};
}

void start_profiler() {
    g_sampling = true;
    std::thread([] {
        while (g_sampling) {
            size_t depth = g_call_depth;
            if (depth > 0 && depth <= kCallStackSize) {
                g_profile[g_call_stack[depth - 1]]++;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }).detach();
}

void start_watch(uint32_t address) {
    std::thread([address] {
        uint32_t last = rd32(address);
        int reported = 0;
        while (reported < 40) {
            uint32_t value = rd32(address);
            if (value == last) {
                continue;
            }
            size_t depth = g_call_depth;
            std::string line;
            char text[96];
            std::snprintf(text, sizeof text, "WATCH %08x: %08x -> %08x in", address, last, value);
            line = text;
            for (size_t i = 0; i < 8 && i < depth && depth <= kCallStackSize; i++) {
                std::snprintf(text, sizeof text, " %08x", g_call_stack[depth - 1 - i]);
                line += text;
            }
            std::fprintf(stderr, "%s\n", line.c_str());
            last = value;
            reported++;
        }
    }).detach();
}

void print_profile() {
    g_sampling = false;
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    dump_memory();
    std::vector<std::pair<uint32_t, uint32_t>> rows(g_profile.begin(), g_profile.end());
    std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    std::fprintf(stderr, "profile (samples per innermost function):\n");
    for (size_t i = 0; i < rows.size() && i < 15; i++) {
        const char* name = find_name(rows[i].first);
        std::fprintf(stderr, "  %08x %6u %s\n", rows[i].first, rows[i].second, name);
    }
}
#else
namespace {

constexpr size_t kHostFrames = 64;
constexpr uintptr_t kLongestFunction = 0x100000;

struct HostFunction {
    uintptr_t start;
    uint32_t guest;
    const char* module;
};

std::vector<HostFunction> host_functions() {
    std::vector<HostFunction> functions;
    for (size_t i = 0; i < g_function_count; i++) {
        functions.push_back({reinterpret_cast<uintptr_t>(g_function_table[i].function), g_function_table[i].address, nullptr});
    }
    for (size_t m = 0; m < g_module_count; m++) {
        const ModuleDescriptor* module = g_module_table[m];
        for (size_t i = 0; i < module->function_count; i++) {
            const ModuleFunction& function = module->functions[i];
            functions.push_back({reinterpret_cast<uintptr_t>(function.function), function.section << 24 | function.offset, module->name});
        }
    }
    std::sort(functions.begin(), functions.end(), [](const HostFunction& a, const HostFunction& b) { return a.start < b.start; });
    return functions;
}

#ifdef __ANDROID__
struct FoundFrames {
    void** frames;
    size_t count;
};

_Unwind_Reason_Code add_host_frame(_Unwind_Context* context, void* data) {
    FoundFrames& found = *static_cast<FoundFrames*>(data);
    uintptr_t address = _Unwind_GetIP(context);
    if (address && found.count < kHostFrames) {
        found.frames[found.count++] = reinterpret_cast<void*>(address);
    }
    return found.count < kHostFrames ? _URC_NO_REASON : _URC_END_OF_STACK;
}
#endif

size_t capture_host_frames(void** frames) {
#ifdef _WIN32
    return RtlCaptureStackBackTrace(0, kHostFrames, frames, nullptr);
#elif defined(__ANDROID__)
    FoundFrames found{frames, 0};
    _Unwind_Backtrace(add_host_frame, &found);
    return found.count;
#elif defined(__SWITCH__)
    (void)frames;
    return 0;
#else
    return static_cast<size_t>(backtrace(frames, static_cast<int>(kHostFrames)));
#endif
}

}

void print_call_stack() {
    void* frames[kHostFrames];
    size_t count = capture_host_frames(frames);
    static const std::vector<HostFunction> functions = host_functions();
    std::fprintf(stderr, "call stack from the host stack (innermost first):");
    size_t shown = 0;
    for (size_t i = 0; i < count && shown < kReportedFrames; i++) {
        uintptr_t address = reinterpret_cast<uintptr_t>(frames[i]);
        auto next = std::upper_bound(functions.begin(), functions.end(), address, [](uintptr_t value, const HostFunction& function) { return value < function.start; });
        if (next == functions.begin() || address - std::prev(next)->start > kLongestFunction) {
            continue;
        }
        const HostFunction& function = *std::prev(next);
        if (function.module) {
            std::fprintf(stderr, " %s:%08x", function.module, function.guest);
        } else {
            const char* name = find_name(function.guest);
            std::fprintf(stderr, " %08x%s%s%s", function.guest, *name ? "(" : "", name, *name ? ")" : "");
        }
        shown++;
    }
    std::fputc(10, stderr);
}

void start_profiler() {}
void start_watch(uint32_t) {}
void print_profile() {}
#endif

namespace {

// The functions called through pointers so far. Most calls waited for this table to come from memory when it was spread over
// 128 KB, so it is small and filled densely: eight functions share a line of the cache, and one that is not at its place is
// at one of the next. Distances from search_and_call instead of pointers halve it.
struct CalledFunction {
    uint32_t address = 0;
    int32_t distance = 0;
};
constexpr uint32_t kCalledBits = 12;
constexpr uint32_t kCalledPlaces = 1u << kCalledBits;
constexpr uint32_t kMostCalled = kCalledPlaces * 3 / 4;
alignas(64) CalledFunction g_called[kCalledPlaces];
uint32_t g_called_count = 0;

inline uint32_t called_place(uint32_t address) {
    return (address * 0x9E3779B1u) >> (32 - kCalledBits);
}

[[gnu::noinline]] void search_and_call(Cpu& c, uint32_t address) {
    const FunctionEntry* end = g_function_table + g_function_count;
    const FunctionEntry* it = std::lower_bound(
        g_function_table, end, address,
        [](const FunctionEntry& entry, uint32_t value) { return entry.address < value; });
    if (it == end || it->address != address) {
        if (!call_module_function(c, address)) {
            missing_function(c, address);
        }
        return;
    }
    intptr_t distance = reinterpret_cast<intptr_t>(it->function) - reinterpret_cast<intptr_t>(&search_and_call);
    if (distance == static_cast<int32_t>(distance) && distance != 0) {
        if (g_called_count >= kMostCalled) { // Start over with those that are called now.
            std::fill(std::begin(g_called), std::end(g_called), CalledFunction{});
            g_called_count = 0;
        }
        uint32_t place = called_place(address);
        while (g_called[place].distance != 0) {
            place = (place + 1) & (kCalledPlaces - 1);
        }
        g_called[place] = {address, static_cast<int32_t>(distance)};
        g_called_count++;
    }
    it->function(c);
}

}

void call(Cpu& c, uint32_t address) {
    for (uint32_t place = called_place(address);; place = (place + 1) & (kCalledPlaces - 1)) {
        const CalledFunction called = g_called[place];
        if (__builtin_expect(called.address == address && called.distance != 0, 1)) {
            reinterpret_cast<void (*)(Cpu&)>(reinterpret_cast<intptr_t>(&search_and_call) + called.distance)(c);
            return;
        }
        if (called.distance == 0) {
            search_and_call(c, address);
            return;
        }
    }
}

void missing_function(Cpu& c, uint32_t address) {
    describe_loaded_modules(address);
    std::fprintf(stderr, "registers at the call: lr=%08x r3=%08x r4=%08x r5=%08x r12=%08x r30=%08x r31=%08x\n", c.lr, c.r[3], c.r[4], c.r[5], c.r[12], c.r[30],
                 c.r[31]);
    uint32_t object = c.r[28];
    uint32_t table = rd32(object);
    std::fprintf(stderr, "r28=%08x vtable=%08x slots:", object, table);
    for (uint32_t i = 0; i < 12; i++) {
        std::fprintf(stderr, " %08x", rd32(table + i * 4));
    }
    std::fputc('\n', stderr);
    fail("call to unknown function %08x", address);
}

void illegal_instruction(Cpu&, uint32_t address, uint32_t word) {
    fail("illegal instruction at %08x: %08x", address, word);
}

void unsupported_instruction(Cpu&, uint32_t address, const char* name) {
    fail("unsupported instruction at %08x: %s", address, name);
}

void unresolved_jump(Cpu&, uint32_t target) {
    fail("unresolved jump to %08x", target);
}

void fatal_error(const char* message) {
    fail("%s", message);
}

void trap(Cpu&, uint32_t address) {
    fail("trap at %08x", address);
}

void system_call(Cpu&) {}

void locked_cache_dma(Cpu& c) {
    constexpr uint32_t kDmaTrigger = 2;
    constexpr uint32_t kDmaLoad = 0x10;
    constexpr uint32_t kDmaClear = 3;
    constexpr uint32_t kBlockSize = 32;
    constexpr uint32_t kMaxBlocks = 128;
    uint32_t dmal = c.spr[923];
    if (!(dmal & kDmaTrigger)) {
        return;
    }
    uint32_t dmau = c.spr[922];
    uint32_t blocks = ((dmau & 0x1F) << 2) | ((dmal >> 2) & 3);
    if (blocks == 0) {
        blocks = kMaxBlocks;
    }
    uint32_t memory = (dmau & 0xFFFFFFE0) & kAddressMask;
    uint32_t cache = dmal & 0xFFFFFFE0;
    uint32_t bytes = blocks * kBlockSize;
    uint32_t cache_offset = cache & (kLockedCacheSize - 1);
    if (cache_offset + bytes > kLockedCacheSize || memory + bytes > kPhysicalSize) {
        fail("locked cache DMA out of range: memory=%08x cache=%08x blocks=%u", memory, cache, blocks);
    }
    if (dmal & kDmaLoad) {
        std::memcpy(host(cache), host(memory), bytes);
    } else {
        std::memcpy(host(memory), host(cache), bytes);
        written::mark(memory, bytes);
    }
    c.spr[923] &= ~kDmaClear;
}

namespace {

bool g_decrementer_armed = false;
uint64_t g_decrementer_deadline = 0;
bool g_decrementer_near = false;

}

bool decrementer_imminent();

void set_decrementer(Cpu& c, uint32_t value) {
    c.spr[22] = value;
    g_decrementer_deadline = time_base() + ((value & 0x80000000u) ? 0 : value);
    g_decrementer_armed = true;
    g_decrementer_near = false;
    if (decrementer_imminent()) {
        g_poll_counter = 1;
    }
}

uint32_t get_decrementer(Cpu&) {
    if (!g_decrementer_armed) {
        return 0x7FFFFFFFu;
    }
    return static_cast<uint32_t>(static_cast<int64_t>(g_decrementer_deadline) - static_cast<int64_t>(time_base()));
}

// On the console a decrementer that is due fires before the interrupted code runs any further. The game relies on
// it: its 60 Hz input alarm and its 30 Hz frame alarm are due together, and the frame must see the input tick,
// or it alternates between one and three logic steps and skips every other frame (15 fps).
bool decrementer_imminent() {
    // Once near it stays near until it is set again, so the clock need not be read any more.
    g_decrementer_near = g_decrementer_near || time_base() + kDecrementerWindow >= g_decrementer_deadline;
    return g_decrementer_armed && g_decrementer_near;
}

bool decrementer_due() {
    return g_decrementer_armed && time_base() >= g_decrementer_deadline;
}

DecrementerState decrementer_state() {
    if (!g_decrementer_armed) {
        return {false, false};
    }
    const uint64_t now = time_base();
    g_decrementer_near = g_decrementer_near || now + kDecrementerWindow >= g_decrementer_deadline;
    return {now >= g_decrementer_deadline, g_decrementer_near};
}

void decrementer_fired() {
    g_decrementer_armed = false;
}

std::chrono::microseconds ticks_ahead(uint64_t tick) {
    return std::chrono::microseconds(static_cast<int64_t>(tick - time_base()) * 1000000 / static_cast<int64_t>(kTimeBaseHz));
}

std::chrono::microseconds decrementer_wait() {
    return g_decrementer_armed ? ticks_ahead(g_decrementer_deadline) : std::chrono::microseconds::max();
}

uint64_t wall_clock_ticks() {
    constexpr int64_t kSecondsFrom1970To2000 = 946684800;
    std::time_t now = std::time(nullptr);
    std::tm local = *std::localtime(&now);
    std::tm utc = *std::gmtime(&now);
    utc.tm_isdst = local.tm_isdst;
    int64_t offset = static_cast<int64_t>(std::difftime(std::mktime(&local), std::mktime(&utc)));
    return static_cast<uint64_t>(static_cast<int64_t>(now) - kSecondsFrom1970To2000 + offset) * kTimeBaseHz;
}

std::atomic<uint64_t> g_frozen_at{0};
std::atomic<uint64_t> g_held_ticks{0};

uint64_t running_time_base() {
    using clock = FastClock;
    static const clock::time_point origin = clock::now();
    static const uint64_t start = wall_clock_ticks();
    uint64_t elapsed = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - origin).count());
    // 243 ticks are 4000 ns. This stays within 64 bits for two years.
    static_assert(kTimeBaseHz / 1000 * 4000 == 243 * 1000000ull);
    return start + elapsed * 243 / 4000;
}

uint64_t time_base() {
    uint64_t frozen = g_frozen_at.load();
    return frozen != 0 ? frozen : running_time_base() - g_held_ticks.load();
}

void freeze_time(bool frozen) {
    if (frozen == (g_frozen_at.load() != 0)) {
        return;
    }
    if (frozen) {
        g_frozen_at = running_time_base() - g_held_ticks.load();
    } else {
        g_held_ticks = running_time_base() - g_frozen_at.load();
        g_frozen_at = 0;
    }
}

}
