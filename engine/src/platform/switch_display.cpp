#include "switch_display.h"

#include <switch.h>
#include <switch2/services/vi2.h>

#include <atomic>

#include "wp/log.h"
#include "wp/switch_diagnostics.h"

namespace wp::switch_display {

namespace {

constexpr u32 kWidth = 1920;
constexpr u32 kHeight = 1080;

std::atomic<bool> g_moved{false};
std::atomic<int> g_refresh{60};
std::atomic<bool> g_docked{false};

}

void* open_window() {
    NWindow* window = nwindowGetDefault();
    Result size = nwindowSetModeDimensions(window, kWidth, kHeight, kWidth, kHeight);
    // A picture at every refresh, and a request for the built-in screen's 120 Hz.
    Result rate = nwindowSetFrameRates(window, 0, 0, true);
    log::write("video", "window %ux%u handheld and docked, result=0x%x, every refresh wanted, result=0x%x", kWidth, kHeight, size, rate);
    WP_SWITCH_MARK("video service: window size result=0x%x, frame rate result=0x%x", size, rate);
    return window;
}

void watch() {
    static AppletOperationMode mode = appletGetOperationMode();
    AppletOperationMode now = appletGetOperationMode();
    g_docked = now == AppletOperationMode_Console;
    if (now != mode) {
        mode = now;
        log::write("video", "the console is now %s", now == AppletOperationMode_Console ? "docked" : "handheld");
        g_moved = true;
    }
    Vi2Display* display = nullptr;
    u32 hz = 0;
    bool variable = false;
    if (R_FAILED(nwindowGetVi2Display(nwindowGetDefault(), &display)) || R_FAILED(vi2QueryDisplayRefreshRate(display, &hz, &variable))) {
        return;
    }
    static bool was_variable = false;
    if (static_cast<int>(hz) != g_refresh.load() || variable != was_variable) {
        log::write("video", "the screen refreshes at %u Hz, variable refresh %s", hz, variable ? "on" : "off");
        was_variable = variable;
        g_refresh = static_cast<int>(hz);
    }
}

bool take_move() {
    return g_moved.load(std::memory_order_relaxed) && g_moved.exchange(false);
}

void move_picture() {
    NWindow* window = nwindowGetDefault();
    Vi2Display* display = nullptr;
    Vi2Layer* layer = nullptr;
    const char* step = "find the picture's layer";
    Result result = nwindowGetVi2Display(window, &display);
    if (R_SUCCEEDED(result)) {
        result = nwindowGetVi2Layer(window, &layer);
    }
    if (R_SUCCEEDED(result)) {
        Vi2Endpoint endpoint;
        vi2CreateEndpoint(&endpoint, display, "default");
        step = "detach";
        result = vi2DetachLayer(layer);
        if (R_SUCCEEDED(result)) {
            step = "clear the selection";
            result = vi2ClearLayerSelection(&endpoint);
        }
        if (R_SUCCEEDED(result)) {
            step = "attach";
            result = vi2AttachLayer(layer, display);
        }
        if (R_SUCCEEDED(result)) {
            step = "select";
            result = vi2SelectLayer(layer, &endpoint);
        }
        vi2CloseEndpoint(&endpoint);
    }
    if (R_FAILED(result)) {
        log::write("video", "the picture could not move to the other screen: %s, result=0x%x", step, result);
        return;
    }
    log::write("video", "the picture moved to the other screen");
}

bool docked() {
    return g_docked.load(std::memory_order_relaxed);
}

int refresh_hz() {
    return g_refresh.load(std::memory_order_relaxed);
}

}
