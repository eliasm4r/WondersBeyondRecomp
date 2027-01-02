// Switch 1: the clocks the system gives the program. Without a request a program in handheld use gets the lowest of the
// graphics clocks that games may choose from, 307 MHz (performance configuration 0x00020003).
#include "switch_clocks.h"

#include <switch.h>

#include <cmath>

#include "wp/log.h"

namespace wp::switch_clocks {

namespace {

double clock_mhz(PcvModuleId module) {
    ClkrstSession session;
    u32 hz = 0;
    if (R_FAILED(clkrstOpenSession(&session, module, 3))) {
        return 0.0;
    }
    if (R_FAILED(clkrstGetClockRate(&session, &hz))) {
        hz = 0;
    }
    clkrstCloseSession(&session);
    return hz / 1e6;
}

bool g_readable = false;

}

void start() {
    Result clocks = clkrstInitialize();
    g_readable = R_SUCCEEDED(clocks);
    Result opened = apmInitialize();
    u32 configuration = 0;
    Result asked = apmGetPerformanceConfiguration(ApmPerformanceMode_Normal, &configuration);
    log::write("clocks", "clock service result=0x%x, performance service result=0x%x, handheld configuration=0x%08x result=0x%x", clocks, opened, configuration, asked);
#ifdef WP_SWITCH_GPU_CONFIGURATION
    // One of the configurations the system offers to games. Docked use keeps its own, 768 MHz.
    Result set = apmSetPerformanceConfiguration(ApmPerformanceMode_Normal, WP_SWITCH_GPU_CONFIGURATION);
    log::write("clocks", "handheld configuration 0x%08x requested, result=0x%x", static_cast<u32>(WP_SWITCH_GPU_CONFIGURATION), set);
#endif
    report();
}

void report() {
    static double last[3] = {-1.0, -1.0, -1.0};
    static int last_mode = -1;
    if (!g_readable) {
        return;
    }
    const double now[3] = {clock_mhz(PcvModuleId_CpuBus), clock_mhz(PcvModuleId_GPU), clock_mhz(PcvModuleId_EMC)};
    const int mode = static_cast<int>(appletGetOperationMode());
    bool changed = mode != last_mode;
    for (int i = 0; i < 3; i++) {
        changed = changed || std::fabs(now[i] - last[i]) > 1.0;
        last[i] = now[i];
    }
    last_mode = mode;
    if (changed) {
        log::write("clocks", "%s, CPU %.0f MHz, graphics %.1f MHz, memory %.0f MHz", mode == AppletOperationMode_Console ? "docked" : "handheld", now[0], now[1], now[2]);
    }
}

}
