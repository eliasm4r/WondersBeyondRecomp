#include "wp/switch_diagnostics.h"

#include <switch.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <malloc.h>

// libnx invokes the handler on a separate stack. Like libnx's example, writing
// to the SD card here is best effort: a damaged filesystem, a stuck I/O lock,
// or a failure before libnx initializes can prevent a report.
extern "C" {
alignas(16) u8 __nx_exception_stack[64 * 1024];
u64 __nx_exception_stack_size = sizeof(__nx_exception_stack);
void _start();
}

namespace {
constexpr const char* kBootPath = "sdmc:/switch/WBrecomp-boot-diagnostic.log";
constexpr const char* kCrashPath = "sdmc:/switch/WBrecomp-crash-diagnostic.log";
Mutex g_boot_log_lock = 0;

void append(const char* path, const char* text) {
    if (std::FILE* file = std::fopen(path, "a")) {
        std::fputs(text, file);
        std::fclose(file);
    }
}

// Test runs hand over the settings that come from the environment on a PC in a file with a NAME=value on each line.
// libnx opens the SD card before it calls constructors; this one comes before those that read the environment.
__attribute__((constructor(101))) void read_environment() {
    std::FILE* file = std::fopen("sdmc:/switch/WBrecomp/environment.txt", "r");
    if (!file) {
        return;
    }
    std::string line;
    for (int c = std::fgetc(file);; c = std::fgetc(file)) {
        if (c != EOF && c != '\n' && c != '\r') {
            line += static_cast<char>(c);
            continue;
        }
        size_t equals = line.find('=');
        if (equals != std::string::npos && equals > 0) {
            setenv(line.substr(0, equals).c_str(), line.c_str() + equals + 1, 1);
        }
        line.clear();
        if (c == EOF) {
            break;
        }
    }
    std::fclose(file);
}
}

namespace wp::switch_diagnostics {

void mark(const char* format, ...) {
    char message[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(message, sizeof message, format, args);
    va_end(args);
    u64 total = 0;
    u64 used = 0;
    Result total_result = svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
    Result used_result = svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
    const struct mallinfo heap = mallinfo();
    char line[896];
    std::snprintf(line, sizeof line, "[tick %llu] %s | process used=%llu total=%llu result=%08x/%08x heap arena=%llu allocated=%llu free=%llu\n",
                  static_cast<unsigned long long>(armGetSystemTick()), message,
                  static_cast<unsigned long long>(used), static_cast<unsigned long long>(total),
                  total_result, used_result, static_cast<unsigned long long>(heap.arena),
                  static_cast<unsigned long long>(heap.uordblks), static_cast<unsigned long long>(heap.fordblks));
    mutexLock(&g_boot_log_lock);
    append(kBootPath, line);
    mutexUnlock(&g_boot_log_lock);
}

void emergency(const char* format, ...) {
    char message[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(message, sizeof message, format, args);
    va_end(args);
    // Do not take the normal boot-log lock: the terminating thread or another
    // thread may hold it. As with the libnx exception handler, I/O is best effort.
    append(kCrashPath, message);
    append(kCrashPath, "\n");
}

void signal(int number) {
    char line[96];
    std::snprintf(line, sizeof line, "C/C++ signal %d (no CPU context available)\n", number);
    append(kCrashPath, line);
}

} // namespace wp::switch_diagnostics

extern "C" void __libnx_exception_handler(ThreadExceptionDump* ctx) {
    if (!ctx) {
        append(kCrashPath, "libnx exception: no context\n");
        return;
    }
    const uintptr_t base = reinterpret_cast<uintptr_t>(&_start);
    const uintptr_t pc = static_cast<uintptr_t>(ctx->pc.x);
    const uintptr_t lr = static_cast<uintptr_t>(ctx->lr.x);
    if (std::FILE* file = std::fopen(kCrashPath, "a")) {
        std::fprintf(file, 
#ifdef __SWITCH2__
                     "\n--- WBrecomp Switch 2 exception ---\n"
#else
                     "\n--- WBrecomp Switch 1 exception ---\n"
#endif
        );
        std::fprintf(file, "base=0x%llx pc=0x%llx lr=0x%llx sp=0x%llx fp=0x%llx\n",
                     static_cast<unsigned long long>(base), static_cast<unsigned long long>(pc),
                     static_cast<unsigned long long>(lr), static_cast<unsigned long long>(ctx->sp.x),
                     static_cast<unsigned long long>(ctx->fp.x));
        if (pc >= base) std::fprintf(file, "pc_minus_base=0x%llx\n", static_cast<unsigned long long>(pc - base));
        if (lr >= base) std::fprintf(file, "lr_minus_base=0x%llx\n", static_cast<unsigned long long>(lr - base));
        std::fprintf(file, "desc=0x%x pstate=0x%x esr=0x%x far=0x%llx\n",
                     ctx->error_desc, ctx->pstate, ctx->esr, static_cast<unsigned long long>(ctx->far.x));
        for (int i = 0; i < 29; ++i) {
            std::fprintf(file, "x%d=0x%llx\n", i, static_cast<unsigned long long>(ctx->cpu_gprs[i].x));
        }
        std::fclose(file);
    }
}
