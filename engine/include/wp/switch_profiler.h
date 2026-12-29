#pragma once

#if defined(WP_SWITCH_PERF_DIAGNOSTICS) || defined(WP_SWITCH2_SAMPLER)
extern "C" void wp_switch_profiler_anchor();

namespace wp::switch_profiler {
constexpr int kGame = 0;
constexpr int kGraphics = 1;
void watch_current_thread(int which);
void stop_boost();
/// Switch 2: samples are only taken while this is on, so that the file holds play and not menus.
void set_wanted(bool wanted);
}
#endif
