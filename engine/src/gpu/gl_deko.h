#pragma once

#include <cstdint>
#include <string>

// The part of OpenGL that gx_render_gl.cpp uses, made for this one renderer on top of deko3d, the graphics library of the
// Switch homebrew toolchain. It hands the commands to the graphics chip with far less work for the processor than a whole
// OpenGL driver.
//
// Differences to OpenGL that the renderer relies on: buffers and textures get new memory when they are filled anew, so
// nothing waits for the graphics chip; shaders are built by a thread of their own; blending with separate factors for
// alpha is sent past deko3d, which mixes them up (0.5.0, dkCmdBufBindBlendStates).

namespace wp::gl_deko {

/// Stands in for eglGetProcAddress. Null for what the renderer can do without.
void* function(const char* name);

/// Where compiled shaders are kept. Call before the first shader is made.
void use_shader_file(const std::string& path);
/// Whether both the compiler and its results are done with every stage of this program. OpenGL's own way of asking waits.
bool program_done(uint32_t program);

/// Tells how many sizes the next TexImage2D for the first one makes room for. `generate`: GenerateMipmap will fill them.
void reserve_levels(uint32_t texture, uint32_t levels, bool generate);
/// The next picture this texture is given as something to draw to is stored compressed, which saves memory accesses.
void compress_target(uint32_t texture);

/// What happened since the last call, for the measuring builds.
struct Counts {
    uint32_t submissions = 0;
    uint32_t draws = 0;
    uint32_t pictures = 0;
    double wait_ms = 0; // For the screen to let go of a picture.
    double longest_ms = 0;
};
Counts take_counts();

class Window {
public:
    bool open();
    bool make_current() { return true; }
    bool release_current() { return true; }
    bool swap();
    bool size(int& width, int& height);
    const char* failed_step() const { return failed_step_; }
    int last_error() const { return 0; }

private:
    const char* failed_step_ = "";
};

}
