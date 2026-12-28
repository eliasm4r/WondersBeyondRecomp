#pragma once

#ifdef WP_SWITCH_DIAGNOSTICS
namespace wp::switch_diagnostics {
void mark(const char* format, ...);
void emergency(const char* format, ...);
void signal(int number);
}
#define WP_SWITCH_MARK(...) ::wp::switch_diagnostics::mark(__VA_ARGS__)
#else
#define WP_SWITCH_MARK(...) ((void)0)
#endif
