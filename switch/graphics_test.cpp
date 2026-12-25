#include <switch.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl32.h>

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

#include "../engine/src/platform/switch_egl_window.h"
#include "graphics_shaders.h"

namespace {

std::string report;

void line(const char* format, ...) {
    char text[2048];
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof text, format, args);
    va_end(args);
    report += text;
    report += '\n';
}

const char* gl_text(GLenum name) {
    const auto* value = glGetString(name);
    return value ? reinterpret_cast<const char*>(value) : "(unavailable)";
}

bool extension(const char* wanted) {
    GLint count = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &count);
    for (GLint i = 0; i < count; ++i) {
        const auto* text = glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(i));
        if (text && std::strcmp(reinterpret_cast<const char*>(text), wanted) == 0) {
            return true;
        }
    }
    return false;
}

std::string es_source(GLenum type, const char* source, bool dual_source) {
    // Match for_context() in gx_render_gl.cpp.
    constexpr const char* desktop = "#version 410 core\n";
    std::string body(source);
    if (body.compare(0, std::strlen(desktop), desktop) == 0) {
        body.erase(0, std::strlen(desktop));
    }
    constexpr const char* image = "#extension GL_ARB_shader_image_load_store : require\n";
    if (body.compare(0, std::strlen(image), image) == 0) {
        body.erase(0, std::strlen(image));
    }
    std::string header = "#version 320 es\n";
    if (type == GL_FRAGMENT_SHADER) {
        header += dual_source ? "#extension GL_EXT_blend_func_extended : require\n" : "#define WP_SINGLE_OUTPUT\n";
    }
    return header + "precision highp float;\nprecision highp int;\nprecision highp sampler2D;\nprecision highp samplerBuffer;\n" + body;
}

GLuint compile(GLenum type, const std::string& source, const char* label) {
    GLuint shader = glCreateShader(type);
    if (!shader) {
        line("%s: glCreateShader failed", label);
        return 0;
    }
    const char* text = source.c_str();
    glShaderSource(shader, 1, &text, nullptr);
    glCompileShader(shader);
    GLint ok = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[4096] = {};
        glGetShaderInfoLog(shader, sizeof log, nullptr, log);
        line("%s compile failed: %s", label, log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

GLuint link(const std::string& vertex, const std::string& fragment, const char* label) {
    GLuint vs = compile(GL_VERTEX_SHADER, vertex, label);
    GLuint fs = compile(GL_FRAGMENT_SHADER, fragment, label);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return 0;
    }
    GLuint program = glCreateProgram();
    if (!program) {
        line("%s: glCreateProgram failed", label);
        glDeleteShader(vs);
        glDeleteShader(fs);
        return 0;
    }
    glAttachShader(program, vs);
    glAttachShader(program, fs);
    glLinkProgram(program);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[4096] = {};
        glGetProgramInfoLog(program, sizeof log, nullptr, log);
        line("%s link failed: %s", label, log);
        glDeleteProgram(program);
        return 0;
    }
    line("%s: PASS", label);
    return program;
}

template <size_t N>
bool check_functions(const char* const (&names)[N], const char* label) {
    unsigned missing = 0;
    for (const char* name : names) {
        if (!eglGetProcAddress(name)) {
            line("Missing %s", name);
            ++missing;
        }
    }
    line("%s: %u/%u available", label, static_cast<unsigned>(N) - missing, static_cast<unsigned>(N));
    return missing == 0;
}

bool test_framebuffer() {
    GLuint framebuffer = 0;
    GLuint textures[2] = {};
    glGenTextures(2, textures);
    glBindTexture(GL_TEXTURE_2D, textures[0]);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glBindTexture(GL_TEXTURE_2D, textures[1]);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT32F, 8, 8, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    glGenFramebuffers(1, &framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, textures[0], 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, textures[1], 0);
    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    unsigned char pixel[4] = {};
    if (status == GL_FRAMEBUFFER_COMPLETE) {
        glClearColor(1.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
    }
    GLenum error = glGetError();
    bool ok = status == GL_FRAMEBUFFER_COMPLETE && error == GL_NO_ERROR &&
              pixel[0] >= 250 && pixel[1] <= 5 && pixel[2] <= 5 && pixel[3] >= 250;
    line("RGBA8/depth32F framebuffer: %s (status 0x%x, error 0x%x)", ok ? "PASS" : "FAIL", status, error);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &framebuffer);
    glDeleteTextures(2, textures);
    return ok;
}

bool test_context_transfer(wp::video::SwitchEglWindow& window) {
    if (!window.release_current()) {
        line("Context release failed: 0x%x", window.last_error());
        return false;
    }
    bool worker_ok = false;
    std::thread worker([&] {
        if (window.make_current()) {
            worker_ok = glGetString(GL_VERSION) != nullptr;
            worker_ok = window.release_current() && worker_ok;
        }
    });
    worker.join();
    if (!worker_ok) {
        line("Worker context transfer failed: %s (0x%x)", window.failed_step(), window.last_error());
    }
    bool returned = window.make_current();
    if (!returned) {
        line("Context return failed: 0x%x", window.last_error());
    }
    line("Cross-thread context transfer: %s", worker_ok && returned ? "PASS" : "FAIL");
    return worker_ok && returned;
}

void write_report() {
    const char* path = "sdmc:/switch/WBrecomp-graphics-test.txt";
    if (std::FILE* file = std::fopen(path, "w")) {
        std::fwrite(report.data(), 1, report.size(), file);
        std::fclose(file);
    } else {
        line("Could not write report to SD card.");
    }
}

bool test_graphics() {
    wp::video::SwitchEglWindow window;
    bool result = false;
    do {
        if (!window.open()) {
            line("EGL %s failed: 0x%x", window.failed_step(), window.last_error());
            break;
        }
        int width = 0;
        int height = 0;
        if (!window.size(width, height)) {
            line("EGL %s failed: 0x%x", window.failed_step(), window.last_error());
            break;
        }
        line("Surface: %dx%d", width, height);
        eglSwapInterval(eglGetCurrentDisplay(), 1);
        if (!test_context_transfer(window)) {
            break;
        }
        line("Vendor: %s", gl_text(GL_VENDOR));
        line("Renderer: %s", gl_text(GL_RENDERER));
        line("GL: %s", gl_text(GL_VERSION));
        line("GLSL: %s", gl_text(GL_SHADING_LANGUAGE_VERSION));
        GLint major = 0, minor = 0, attributes = 0;
        glGetIntegerv(GL_MAJOR_VERSION, &major);
        glGetIntegerv(GL_MINOR_VERSION, &minor);
        glGetIntegerv(GL_MAX_VERTEX_ATTRIBS, &attributes);
        line("Version: %d.%d, vertex attributes: %d", major, minor, attributes);
        bool dual = extension("GL_EXT_blend_func_extended");
        line("Dual-source blending extension: %s", dual ? "yes" : "no");
        bool required = check_functions(kRequiredFunctions, "Required GL functions");
        check_functions(kRunFunctions, "Optional run-path functions");
        bool framebuffer = test_framebuffer();
        bool version_ok = major > 3 || (major == 3 && minor >= 2);
        line("ES 3.2 minimum: %s", version_ok ? "PASS" : "FAIL");

        std::string tev_fragment = std::string("#version 410 core\n") + kTevFragment;
        std::string early_fragment = std::string("#version 410 core\n#extension GL_ARB_shader_image_load_store : require\nlayout(early_fragment_tests) in;\n") + kTevFragment;
        GLuint tev = link(es_source(GL_VERTEX_SHADER, kTevVertex, dual), es_source(GL_FRAGMENT_SHADER, tev_fragment.c_str(), dual), "Game TEV shader");
        GLuint early = link(es_source(GL_VERTEX_SHADER, kTevVertex, dual), es_source(GL_FRAGMENT_SHADER, early_fragment.c_str(), dual), "Game early TEV shader");
        GLuint present = link(es_source(GL_VERTEX_SHADER, kFullscreenVertex, dual), es_source(GL_FRAGMENT_SHADER, kPresentFragment, dual), "Game present shader");
        if (tev) glDeleteProgram(tev);
        if (early) glDeleteProgram(early);
        if (present) glDeleteProgram(present);

        // A visible GPU clear also confirms that buffers can be swapped.
        result = version_ok && required && framebuffer && tev && early && present;
        bool swapped = false;
        bool swap_failed = false;
        for (int frame = 0; frame < 120 && appletMainLoop(); ++frame) {
            glClearColor(result ? 0.0f : 0.7f, result ? 0.5f : 0.0f, 0.1f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            if (!window.swap()) {
                line("Swap failed: 0x%x", window.last_error());
                result = false;
                swap_failed = true;
                break;
            }
            swapped = true;
        }
        if (!swapped) result = false;
        line("Screen swap: %s", swapped && !swap_failed ? "PASS" : "FAIL");
    } while (false);
    window.close();
    return result;
}

} // namespace

int main() {
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);
    line("WondersBeyondRecomp graphics diagnostic");
    const bool ok = test_graphics();
    line("Overall: %s", ok ? "PASS" : "FAIL");
    write_report();

    // libnx's console and Mesa must not own the display simultaneously.
    consoleInit(nullptr);
    std::printf("%s\nReport: sdmc:/switch/WBrecomp-graphics-test.txt\nPress + to exit.\n", report.c_str());
    while (appletMainLoop()) {
        padUpdate(&pad);
        if (padGetButtonsDown(&pad) & HidNpadButton_Plus) break;
        consoleUpdate(nullptr);
    }
    consoleExit(nullptr);
    return 0;
}
