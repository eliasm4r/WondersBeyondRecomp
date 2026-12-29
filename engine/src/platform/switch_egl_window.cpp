#include "switch_egl_window.h"
#include "wp/switch_diagnostics.h"

#include <EGL/eglext.h>
#include <switch.h>
#include <atomic>
#include <climits>

namespace wp::video {

SwitchEglWindow::~SwitchEglWindow() {
    close();
}

bool SwitchEglWindow::fail(const char* step) {
    failed_step_ = step;
    last_error_ = eglGetError();
    return false;
}

bool SwitchEglWindow::open() {
    if (display_ != EGL_NO_DISPLAY) {
        failed_step_ = "already open";
        last_error_ = EGL_SUCCESS;
        return false;
    }
    display_ = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (display_ == EGL_NO_DISPLAY) {
        return fail("get display");
    }
    if (!eglInitialize(display_, nullptr, nullptr)) {
        fail("initialize");
        close();
        return false;
    }
    initialized_ = true;
    if (!eglBindAPI(EGL_OPENGL_ES_API)) {
        fail("bind ES API");
        close();
        return false;
    }
    EGLConfig config{};
    EGLint count = 0;
    const EGLint attributes[] = {EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT_KHR,
                                 EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE};
    if (!eglChooseConfig(display_, attributes, &config, 1, &count) || !count) {
        fail("choose ES3 config");
        close();
        return false;
    }
    surface_ = eglCreateWindowSurface(display_, config, nwindowGetDefault(), nullptr);
    if (surface_ == EGL_NO_SURFACE) {
        fail("create surface");
        close();
        return false;
    }
    const EGLint context_attributes[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    context_ = eglCreateContext(display_, config, EGL_NO_CONTEXT, context_attributes);
    if (context_ == EGL_NO_CONTEXT) {
        fail("create context");
        close();
        return false;
    }
    if (!make_current()) {
        close();
        return false;
    }
    failed_step_ = "";
    last_error_ = EGL_SUCCESS;
    return true;
}

bool SwitchEglWindow::make_current() {
    if (!eglMakeCurrent(display_, surface_, surface_, context_)) {
        return fail("make current");
    }
    return true;
}

bool SwitchEglWindow::release_current() {
    if (!eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT)) {
        return fail("release current");
    }
    return true;
}

bool SwitchEglWindow::swap() {
    if (!eglSwapBuffers(display_, surface_)) {
        return fail("swap buffers");
    }
    return true;
}

bool SwitchEglWindow::size(int& width, int& height) {
    EGLint w = 0;
    EGLint h = 0;
    const EGLBoolean width_ok = eglQuerySurface(display_, surface_, EGL_WIDTH, &w);
    const EGLint width_error = width_ok ? EGL_SUCCESS : eglGetError();
    const EGLBoolean height_ok = eglQuerySurface(display_, surface_, EGL_HEIGHT, &h);
    const EGLint height_error = height_ok ? EGL_SUCCESS : eglGetError();
    const bool egl_valid = width_ok && height_ok && w > 0 && h > 0;
#ifdef WP_SWITCH_DIAGNOSTICS
    static std::atomic_flag first_query = ATOMIC_FLAG_INIT;
    const bool report_query = !first_query.test_and_set();
#else
    constexpr bool report_query = false;
#endif
    u32 native_width = 0;
    u32 native_height = 0;
    Result native_result = 0;
    if (!egl_valid || report_query) {
        native_result = nwindowGetDimensions(nwindowGetDefault(), &native_width, &native_height);
    }
    if (report_query) {
        WP_SWITCH_MARK("presentation: EGL size width=%d ok=%d error=0x%x height=%d ok=%d error=0x%x; native=%ux%u result=0x%x",
                       w, width_ok, width_error, h, height_ok, height_error, native_width, native_height, native_result);
    }
    if (egl_valid) {
        width = w;
        height = h;
        return true;
    }
    if (R_SUCCEEDED(native_result) && native_width > 0 && native_height > 0 &&
        native_width <= INT_MAX && native_height <= INT_MAX) {
        width = static_cast<int>(native_width);
        height = static_cast<int>(native_height);
#ifdef WP_SWITCH_DIAGNOSTICS
        static std::atomic_flag used_fallback = ATOMIC_FLAG_INIT;
        if (!used_fallback.test_and_set())
            WP_SWITCH_MARK("presentation: using native window size %dx%d (EGL=%dx%d ok=%d/%d)",
                           width, height, w, h, width_ok, height_ok);
#endif
        return true;
    }
    width = height = 0;
    failed_step_ = "query surface/native size";
    last_error_ = !width_ok ? width_error : !height_ok ? height_error : EGL_SUCCESS;
#ifdef WP_SWITCH_DIAGNOSTICS
    static std::atomic_flag invalid = ATOMIC_FLAG_INIT;
    if (!invalid.test_and_set())
        WP_SWITCH_MARK("presentation: no usable size: EGL=%dx%d ok=%d/%d errors=0x%x/0x%x native=%ux%u result=0x%x",
                       w, h, width_ok, height_ok, width_error, height_error, native_width, native_height, native_result);
#endif
    return false;
}

void SwitchEglWindow::close() {
    if (initialized_) {
        if (eglGetCurrentContext() == context_) {
            eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        }
        if (context_ != EGL_NO_CONTEXT) eglDestroyContext(display_, context_);
        if (surface_ != EGL_NO_SURFACE) eglDestroySurface(display_, surface_);
        eglTerminate(display_);
    }
    display_ = EGL_NO_DISPLAY;
    surface_ = EGL_NO_SURFACE;
    context_ = EGL_NO_CONTEXT;
    initialized_ = false;
}

} // namespace wp::video
