// Host test of the actual Switch size-selection implementation using fakes.
// Does not replace testing EGL or NWindow on hardware.
#include "EGL/egl.h"
#include "switch.h"
#include "../engine/src/platform/switch_egl_window.h"
#include <cassert>
#include <climits>

static int egl_width, egl_height, native_calls;
static bool width_ok = true, height_ok = true;
static u32 native_width, native_height;
static Result native_error;

extern "C" {
EGLint eglGetError() { return 0x300d; }
EGLDisplay eglGetDisplay(void*) { return nullptr; }
EGLBoolean eglInitialize(EGLDisplay, EGLint*, EGLint*) { return 1; }
EGLBoolean eglBindAPI(int) { return 1; }
EGLBoolean eglChooseConfig(EGLDisplay, const EGLint*, EGLConfig*, EGLint, EGLint*) { return 1; }
EGLSurface eglCreateWindowSurface(EGLDisplay, EGLConfig, void*, const EGLint*) { return nullptr; }
EGLContext eglCreateContext(EGLDisplay, EGLConfig, EGLContext, const EGLint*) { return nullptr; }
EGLBoolean eglMakeCurrent(EGLDisplay, EGLSurface, EGLSurface, EGLContext) { return 1; }
EGLBoolean eglSwapBuffers(EGLDisplay, EGLSurface) { return 1; }
EGLBoolean eglQuerySurface(EGLDisplay, EGLSurface, EGLint key, EGLint* out) {
    if (key == EGL_WIDTH && width_ok) { *out = egl_width; return 1; }
    if (key == EGL_HEIGHT && height_ok) { *out = egl_height; return 1; }
    return 0;
}
EGLContext eglGetCurrentContext() { return nullptr; }
EGLBoolean eglDestroyContext(EGLDisplay, EGLContext) { return 1; }
EGLBoolean eglDestroySurface(EGLDisplay, EGLSurface) { return 1; }
EGLBoolean eglTerminate(EGLDisplay) { return 1; }
}
NWindow* nwindowGetDefault() { static NWindow window; return &window; }
Result nwindowGetDimensions(NWindow*, u32* w, u32* h) {
    ++native_calls;
    *w = native_width;
    *h = native_height;
    return native_error;
}

int main() {
    wp::video::SwitchEglWindow window;
    int w = -1, h = -1;

    egl_width = 640; egl_height = 480;
    assert(window.size(w, h) && w == 640 && h == 480 && native_calls == 0);

    egl_width = egl_height = 0;
    native_width = 1280; native_height = 720;
    assert(window.size(w, h) && w == 1280 && h == 720 && native_calls == 1);

    width_ok = false; height_ok = true; egl_height = 480;
    assert(window.size(w, h) && w == 1280 && h == 720);

    native_error = 1;
    assert(!window.size(w, h) && w == 0 && h == 0 && window.last_error() == 0x300d);

    native_error = 0; native_width = 0; width_ok = true; egl_width = 0;
    assert(!window.size(w, h) && window.last_error() == EGL_SUCCESS);

    native_width = static_cast<u32>(INT_MAX) + 1u;
    assert(!window.size(w, h));
}
