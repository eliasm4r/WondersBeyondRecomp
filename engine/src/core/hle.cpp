#include "wp/hle.h"

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "wp/format.h"
#include "wp/game.h"
#include "wp/threads.h"
#include "wp/runtime.h"

namespace wp {

namespace {

constexpr const char* kSilentPrefix = "HleZero_";

struct Replacement {
    const char* name;
    HleFunction function;
};

std::string read_guest_string(uint32_t address) {
    std::string text;
    for (char ch; (ch = static_cast<char>(rd8(address))) != 0 && text.size() < 256; address++) {
        text.push_back(ch);
    }
    return text;
}

void do_nothing(Cpu&) {}

void return_zero(Cpu& c) {
    c.r[3] = 0;
}

void os_panic(Cpu& c) {
    std::string message = "PANIC in " + read_guest_string(c.r[3]) + " on line " + std::to_string(c.r[4]) + ": " +
                          format_guest(c, c.r[5], 6);
    fatal_error(message.c_str());
}

uint8_t* host_range(uint32_t address, uint32_t size) {
    if (slow_address(address) && (address & 0xF0000000) != kLockedCacheBase) {
        return nullptr;
    }
    uint8_t* first = host(address);
    return host(address + size - 1) - first == static_cast<std::ptrdiff_t>(size - 1) ? first : nullptr;
}

void guest_memcpy(Cpu& c) {
    uint32_t size = c.r[5];
    if (size == 0) {
        return;
    }
    uint8_t* destination = host_range(c.r[3], size);
    uint8_t* source = host_range(c.r[4], size);
    if (destination && source) {
        std::memmove(destination, source, size);
        return;
    }
    if (c.r[3] > c.r[4]) {
        for (uint32_t i = size; i-- > 0;) {
            wr8(c.r[3] + i, rd8(c.r[4] + i));
        }
    } else {
        for (uint32_t i = 0; i < size; i++) {
            wr8(c.r[3] + i, rd8(c.r[4] + i));
        }
    }
}

void guest_fill(Cpu& c) {
    uint32_t size = c.r[5];
    if (size == 0) {
        return;
    }
    if (uint8_t* destination = host_range(c.r[3], size)) {
        std::memset(destination, static_cast<uint8_t>(c.r[4]), size);
        return;
    }
    for (uint32_t i = 0; i < size; i++) {
        wr8(c.r[3] + i, static_cast<uint8_t>(c.r[4]));
    }
}

void switch_fiber(Cpu& c) {
    uint32_t function = c.r[3];
    c.r[1] = c.r[4];
    call(c, function);
}

const Replacement kReplacements[] = {
    {"OSRealModeCall", do_nothing},
    {"OSPanic", os_panic},
    {"OSLoadContext", load_context},
    {"OSSwitchFiber", switch_fiber},
    {"longjmp", long_jump},
    {"memcpy", guest_memcpy},
    {"memset", guest_fill},
    {"__fill_mem", guest_fill},
};

}

HleFunction find_replacement(const char* name) {
    if (std::strncmp(name, kSilentPrefix, std::strlen(kSilentPrefix)) == 0) {
        return return_zero;
    }
    if (HleFunction function = game::replacement(name)) {
        return function;
    }
    for (const Replacement& replacement : kReplacements) {
        if (std::strcmp(replacement.name, name) == 0) {
            return replacement.function;
        }
    }
    std::fprintf(stderr, "no runtime handler for replaced function %s\n", name);
    std::abort();
}

HookFunction find_hook(const char* name) {
    if (HookFunction function = game::hook(name)) {
        return function;
    }
    std::fprintf(stderr, "no runtime handler for hooked function %s\n", name);
    std::abort();
}

}
