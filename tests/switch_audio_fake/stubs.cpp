#include <cstdarg>
#include <cstdio>
#include "wp/fast_clock.h"
#include "wp/settings.h"
#include <cstdint>
namespace wp {
FastClock::time_point FastClock::now() noexcept { return time_point(std::chrono::duration_cast<duration>(std::chrono::steady_clock::now().time_since_epoch())); }
namespace log { void write(const char*, const char* f, ...) { va_list a; va_start(a, f); std::vfprintf(stderr, f, a); va_end(a); std::fputc('\n', stderr); } }
namespace mmio { uint32_t read32(uint32_t) { return 0; } void write32(uint32_t, uint32_t) {} }
namespace settings { bool LiveFlag::operator()() const { return false; } int LiveNumber::operator()() const { return 100; } }
}
