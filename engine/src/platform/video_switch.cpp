#include "wp/video.h"

#include "gl_window.h"
#ifdef WP_DEKO3D
#include "../gpu/gl_deko.h"
#else
#include "switch_egl_window.h"
#endif
#ifdef __SWITCH2__
#include "switch_display.h"
#else
#include "switch_clocks.h"
#endif

#include <switch.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <mutex>

#include "wp/achievements.h"
#include "wp/audio.h"
#include "wp/big_stack.h"
#include "wp/game.h"
#include "wp/gx.h"
#include "wp/gx_render.h"
#include "wp/hint.h"
#include "wp/log.h"
#include "wp/nand.h"
#include "wp/options_window.h"
#include "wp/perf_overlay.h"
#include "wp/settings.h"
#include "wp/switch_diagnostics.h"
#include "wp/switch_profiler.h"
#include "wp/ui_text.h"

#ifdef WP_VULKAN
namespace wp::gx::render {
bool choose_vulkan();
}
#endif

namespace wp::video {
namespace {

#ifdef WP_DEKO3D
gl_deko::Window g_window;
#else
SwitchEglWindow g_window;
#endif
std::mutex g_lock;
std::condition_variable g_changed;
bool g_requested = false;
bool g_initialized = false;
bool g_ready = false;
// Vulkan draws straight to the console's window; OpenGL goes through g_window.
bool g_vulkan = false;
double g_aspect = 4.0 / 3.0;

bool open_vulkan() {
#ifdef WP_VULKAN
    bool usable = false;
    // The driver compiles shaders while it opens, which takes more stack than this thread may have.
    run_with_stack(size_t{8} << 20, [&usable] { usable = gx::render::choose_vulkan(); });
    WP_SWITCH_MARK("video service: Vulkan %s", usable ? "ready" : "not usable, trying OpenGL");
    return usable;
#else
    return false;
#endif
}

void apply_interface_language() {
    ui::set_language(settings::text("system.interface_language", "WP_INTERFACE_LANGUAGE"));
}

// Says how the menu opens, at every start until it has been opened once.
void show_menu_tip() {
    constexpr double kFrom = 8.0;
    constexpr double kUntil = 23.0;
    constexpr int kSteps = 30;
    static const auto started = std::chrono::steady_clock::now();
    static bool over = settings::flag("system.menu_found", nullptr);
    static int drawn = -1;
    if (over) {
        return;
    }
    double age = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    bool found = options::menu_open();
    if (found) {
        settings::store("system.menu_found", "1");
    }
    if (found || age >= kUntil) {
        over = true;
        hint::clear_note();
        return;
    }
    int step = static_cast<int>((age - kFrom) / (kUntil - kFrom) * kSteps);
    if (age >= kFrom && step != drawn) {
        drawn = step;
        hint::note({ui::label("hint.open_menu")}, 1.0 - static_cast<double>(step) / kSteps);
    }
}

// The options menu (+ and - together) and the frame rate counter.
void serve_menu() {
    show_menu_tip();
    if (options::poll_gamepads(nullptr) == "system.interface_language") {
        apply_interface_language();
        options::refresh_menu(nullptr);
    }
    perf::update();
}

#ifdef __SWITCH2__
// The system closes the graphics card when the program ends, so the graphics thread must not be using it then.
std::atomic<bool> g_closing{false};
std::atomic<bool> g_drawing_stopped{false};

void stop_drawing() {
    g_closing = true;
    for (int wait = 0; wait < 50 && !g_drawing_stopped.load(); wait++) {
        svcSleepThread(10'000'000);
    }
}

void stop_here_when_closing() {
    if (!g_closing.load(std::memory_order_relaxed)) {
        return;
    }
    g_drawing_stopped = true;
    for (;;) {
        svcSleepThread(1'000'000'000);
    }
}
#endif

} // namespace

void start() {
    g_aspect = nand::widescreen() ? 16.0 / 9.0 : 4.0 / 3.0;
    apply_interface_language();
    std::lock_guard<std::mutex> lock(g_lock);
    g_requested = true;
    g_changed.notify_all();
}

void serve_main_thread() {
    WP_SWITCH_MARK("video service: waiting for request");
    {
        std::unique_lock<std::mutex> lock(g_lock);
        g_changed.wait(lock, [] { return g_requested; });
    }
#ifdef __SWITCH2__
    switch_display::open_window();
    switch_display::watch();
#else
    switch_clocks::start();
#endif
    bool vulkan = open_vulkan();
    bool ready = vulkan;
    if (!vulkan) {
        WP_SWITCH_MARK("video service: opening EGL");
        ready = g_window.open();
        if (ready) {
            WP_SWITCH_MARK("video service: EGL open; releasing context");
            ready = g_window.release_current();
        }
        if (!ready) {
            WP_SWITCH_MARK("video service: EGL FAILED at %s error=0x%x", g_window.failed_step(), g_window.last_error());
            std::fprintf(stderr, "Switch EGL %s failed: 0x%x\n", g_window.failed_step(), g_window.last_error());
            log::write("video", "Switch EGL %s failed: 0x%x", g_window.failed_step(), g_window.last_error());
            log::flush();
        }
        WP_SWITCH_MARK("video service: EGL ready and released");
    }
    {
        std::lock_guard<std::mutex> lock(g_lock);
        g_vulkan = vulkan;
        g_ready = ready;
        g_initialized = true;
        g_changed.notify_all();
    }
    if (!ready) {
        std::_Exit(1);
    }
    for (uint32_t turn = 0; appletMainLoop(); turn++) {
#ifdef __SWITCH2__
        if (turn % 8 == 0) {
            switch_display::watch();
        }
#else
        if (turn % 300 == 0) {
            switch_clocks::report();
        }
#endif
        serve_menu();
        svcSleepThread(16'000'000);
    }
#ifdef WP_SWITCH_PERF_DIAGNOSTICS
    switch_profiler::stop_boost();
#endif
#ifdef __SWITCH2__
    stop_drawing();
#endif
    achievements::finish_writing();
    audio::stop_output();
    // The game and graphics worker are still running. Do not destroy the EGL
    // context from this thread while another thread owns it.
    log::flush();
    std::_Exit(0);
}

bool make_gl_current() {
    WP_SWITCH_MARK("GPU: waiting for EGL");
    std::unique_lock<std::mutex> lock(g_lock);
    g_changed.wait(lock, [] { return g_initialized; });
    if (!g_ready || !g_window.make_current()) {
        WP_SWITCH_MARK("GPU: make current FAILED error=0x%x", g_window.last_error());
        std::fprintf(stderr, "Switch EGL make current failed: 0x%x\n", g_window.last_error());
        return false;
    }
    WP_SWITCH_MARK("GPU: EGL context current");
    return true;
}

bool swap_gl_window() {
#ifdef __SWITCH2__
    if (switch_display::take_move()) {
        switch_display::move_picture();
    }
#endif
#ifdef WP_SWITCH_DIAGNOSTICS
    static std::atomic_flag attempted = ATOMIC_FLAG_INIT;
    if (!attempted.test_and_set()) WP_SWITCH_MARK("GPU: first buffer swap starting");
#endif
    if (!g_window.swap()) {
#ifdef WP_SWITCH_DIAGNOSTICS
        static std::atomic_flag failed = ATOMIC_FLAG_INIT;
        if (!failed.test_and_set()) WP_SWITCH_MARK("GPU: swap FAILED error=0x%x", g_window.last_error());
#endif
        log::write("video", "Switch EGL swap failed: 0x%x", g_window.last_error());
        return false;
    }
#ifdef WP_SWITCH_DIAGNOSTICS
    static std::atomic_flag shown = ATOMIC_FLAG_INIT;
    if (!shown.test_and_set()) WP_SWITCH_MARK("GPU: first buffer swap succeeded");
#endif
    return true;
}

void* window_handle() {
    std::lock_guard<std::mutex> lock(g_lock);
    if (!g_ready) {
        return nullptr;
    }
    return g_vulkan ? static_cast<void*>(nwindowGetDefault()) : &g_window;
}

bool client_size(int& width, int& height) {
    // The menu asks from another thread than the one that draws, so the window answers and not the drawing surface.
    u32 window_width = 0;
    u32 window_height = 0;
    if (R_SUCCEEDED(nwindowGetDimensions(nwindowGetDefault(), &window_width, &window_height)) && window_width > 0 && window_height > 0) {
        width = static_cast<int>(window_width);
        height = static_cast<int>(window_height);
        return true;
    }
    return !g_vulkan && g_window.size(width, height);
}

void present() {
#ifdef WP_SWITCH_DIAGNOSTICS
    static std::atomic_flag called = ATOMIC_FLAG_INIT;
    if (!called.test_and_set()) WP_SWITCH_MARK("video: first present requested");
#endif
    game::retrace();
    // Queue presentation on the same GPU thread that owns the EGL context.
    gx::run_frame_task([] {
#ifdef __SWITCH2__
        stop_here_when_closing();
#endif
#ifdef WP_SWITCH_DIAGNOSTICS
        static std::atomic_flag entered = ATOMIC_FLAG_INIT;
        if (!entered.test_and_set()) WP_SWITCH_MARK("presentation: GPU frame task executing");
#endif
        if (void* window = window_handle()) {
            gx::render::present_frame(window, g_aspect);
        } else {
#ifdef WP_SWITCH_DIAGNOSTICS
            static std::atomic_flag missing = ATOMIC_FLAG_INIT;
            if (!missing.test_and_set()) WP_SWITCH_MARK("presentation: no ready window");
#endif
        }
    });
}

void park_while_background() {}
bool background_wanted() { return false; }
void* metal_view() { return nullptr; }

int vulkan_window() {
    std::unique_lock<std::mutex> lock(g_lock);
    if (!g_requested) {
        return -1;
    }
    g_changed.wait(lock, [] { return g_initialized; });
    return g_vulkan ? 1 : 0;
}

int display_rate(int, int& highest) {
#ifdef __SWITCH2__
    highest = switch_display::refresh_hz();
#else
    highest = 0;
#endif
    return highest;
}

void update_statistics(double) {}
void save_next_frame(const char*) {}
bool window_focused() { return true; }
bool key_down(int) { return false; }
void set_clipboard(const std::string&) {}
std::string clipboard() { return {}; }
bool cursor_position(long&, long&) { return false; }
bool cursor_on_image(float&, float&) { return false; }

bool image_point(long x, long y, long width, long height, float& out_x, float& out_y) {
    if (width <= 0 || height <= 0 || x < 0 || y < 0 || x >= width || y >= height) {
        return false;
    }
    out_x = static_cast<float>(2.0 * x / width - 1.0);
    out_y = static_cast<float>(2.0 * y / height - 1.0);
    return true;
}

} // namespace wp::video
