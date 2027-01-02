#pragma once

#include <csetjmp>

#include "wp/cpu.h"

#if defined(_WIN32) && defined(__x86_64__)
#undef setjmp
#define setjmp(point) _setjmp((point), nullptr)
#endif

namespace wp {

void save_context(Cpu& c, std::jmp_buf* point);
void resume_context(Cpu& c);
void save_jump(Cpu& c, std::jmp_buf* point);
void resume_jump(Cpu& c);
[[noreturn]] WP_GUEST_RARE void bad_resume(Cpu& c);

extern WP_GUEST_DIRECT uint32_t g_resume_address;
extern WP_GUEST_DIRECT uint32_t g_taken_resume_address;

#ifdef WP_FAST_GUEST
[[gnu::cold, gnu::noinline]]
#endif
inline uint32_t take_resume_address() {
    g_taken_resume_address = g_resume_address;
    g_resume_address = 0;
    return g_taken_resume_address;
}

}
