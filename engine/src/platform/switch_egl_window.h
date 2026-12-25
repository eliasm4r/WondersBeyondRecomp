#pragma once

#include <EGL/egl.h>

namespace wp::video {

// All methods must be called by the current context owner. To move the
// context to another thread, release it on the old owner first.
class SwitchEglWindow {
public:
    SwitchEglWindow() = default;
    ~SwitchEglWindow();
    SwitchEglWindow(const SwitchEglWindow&) = delete;
    SwitchEglWindow& operator=(const SwitchEglWindow&) = delete;

    bool open();
    bool make_current();
    bool release_current();
    bool swap();
    bool size(int& width, int& height);
    void close();

    const char* failed_step() const { return failed_step_; }
    EGLint last_error() const { return last_error_; }

private:
    bool fail(const char* step);

    EGLDisplay display_ = EGL_NO_DISPLAY;
    EGLSurface surface_ = EGL_NO_SURFACE;
    EGLContext context_ = EGL_NO_CONTEXT;
    bool initialized_ = false;
    const char* failed_step_ = "";
    EGLint last_error_ = EGL_SUCCESS;
};

} // namespace wp::video
