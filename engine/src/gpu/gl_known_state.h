#pragma once

#include <cstdint>

// The renderer sets its whole state again for every batch, and most of it is what the batch before already had. The
// functions here stand in front of the OpenGL ones of the same name and leave out the calls that would change nothing.
// The driver spends far more on them, and some make it prepare unchanged textures again.
//
// This only holds while every OpenGL call of the context goes through the same table of functions.

namespace wp::gx::render {

template <typename Gl>
struct KnownState {
    static constexpr GLuint kUnknown = 0xFFFFFFFFu;
    static constexpr uint32_t kUnits = 16;

    struct Values {
        GLenum unit = kUnknown;
        GLuint pictures[kUnits];
        GLuint buffers[kUnits];
        GLuint samplers[kUnits];
        GLuint program = kUnknown;
        GLuint layout = kUnknown;
        GLuint framebuffer = kUnknown;
        uint32_t enabled[4] = {kUnknown, kUnknown, kUnknown, kUnknown};
        GLenum blend[4] = {kUnknown, kUnknown, kUnknown, kUnknown};
        GLenum equation[2] = {kUnknown, kUnknown};
        uint32_t color_mask = kUnknown;
        uint32_t depth_mask = kUnknown;
        GLenum depth_function = kUnknown;
        GLenum cull = kUnknown;
        bool viewport_known = false;
        bool scissor_known = false;
        GLint viewport[4] = {};
        GLint scissor[4] = {};

        Values() {
            for (uint32_t i = 0; i < kUnits; i++) {
                pictures[i] = buffers[i] = samplers[i] = kUnknown;
            }
        }
    };

    static inline Gl driver;
    static inline Values now;
    static inline uint32_t skipped = 0;

    /// Puts the functions below in front of those in the table.
    static void install(Gl& gl) {
        driver = gl;
        now = Values();
        gl.ActiveTexture = active_texture;
        gl.BindTexture = bind_texture;
        gl.DeleteTextures = delete_textures;
        gl.BindSampler = bind_sampler;
        gl.DeleteSamplers = delete_samplers;
        gl.UseProgram = use_program;
        gl.BindVertexArray = bind_vertex_array;
        gl.BindFramebuffer = bind_framebuffer;
        gl.DeleteFramebuffers = delete_framebuffers;
        gl.Enable = enable;
        gl.Disable = disable;
        gl.BlendFuncSeparate = blend_function;
        gl.BlendEquationSeparate = blend_equation;
        gl.ColorMask = color_mask;
        gl.DepthFunc = depth_function;
        gl.DepthMask = depth_mask;
        gl.CullFace = cull_face;
        gl.Viewport = viewport;
        gl.Scissor = scissor;
    }

    static bool has_texture(GLuint unit, GLenum target, GLuint texture) {
        bool same = unit < kUnits && (target == GL_TEXTURE_2D ? now.pictures[unit] : target == GL_TEXTURE_BUFFER ? now.buffers[unit] : kUnknown) == texture;
        skipped += same ? 1 : 0;
        return same;
    }

private:
    /// Notes the new value; true if the driver has it already.
    template <typename T>
    static bool same(T& known, T wanted) {
        if (known == wanted) {
            skipped++;
            return true;
        }
        known = wanted;
        return false;
    }

    static bool same_box(bool& known, GLint* box, GLint x, GLint y, GLint width, GLint height) {
        if (known && box[0] == x && box[1] == y && box[2] == width && box[3] == height) {
            skipped++;
            return true;
        }
        known = true;
        box[0] = x;
        box[1] = y;
        box[2] = width;
        box[3] = height;
        return false;
    }

    static void APIENTRY active_texture(GLenum unit) {
        if (!same(now.unit, unit)) {
            driver.ActiveTexture(unit);
        }
    }

    static void APIENTRY bind_texture(GLenum target, GLuint texture) {
        uint32_t unit = now.unit - GL_TEXTURE0;
        GLuint* bound = unit >= kUnits ? nullptr : target == GL_TEXTURE_2D ? &now.pictures[unit] : target == GL_TEXTURE_BUFFER ? &now.buffers[unit] : nullptr;
        if (!bound || !same(*bound, texture)) {
            driver.BindTexture(target, texture);
        }
    }

    // Deleting something that is bound leaves nothing bound, and its name may be given out again.
    static void unbind(GLuint* bound, uint32_t count, GLsizei deleted, const GLuint* names) {
        for (GLsizei i = 0; i < deleted; i++) {
            for (uint32_t k = 0; k < count; k++) {
                if (names[i] != 0 && bound[k] == names[i]) {
                    bound[k] = kUnknown;
                }
            }
        }
    }

    static void APIENTRY delete_textures(GLsizei count, const GLuint* names) {
        unbind(now.pictures, kUnits, count, names);
        unbind(now.buffers, kUnits, count, names);
        driver.DeleteTextures(count, names);
    }

    static void APIENTRY bind_sampler(GLuint unit, GLuint sampler) {
        if (unit >= kUnits || !same(now.samplers[unit], sampler)) {
            driver.BindSampler(unit, sampler);
        }
    }

    static void APIENTRY delete_samplers(GLsizei count, const GLuint* names) {
        unbind(now.samplers, kUnits, count, names);
        driver.DeleteSamplers(count, names);
    }

    static void APIENTRY use_program(GLuint program) {
        if (!same(now.program, program)) {
            driver.UseProgram(program);
        }
    }

    static void APIENTRY bind_vertex_array(GLuint layout) {
        if (!same(now.layout, layout)) {
            driver.BindVertexArray(layout);
        }
    }

    static void APIENTRY bind_framebuffer(GLenum target, GLuint framebuffer) {
        if (target != GL_FRAMEBUFFER) {
            now.framebuffer = kUnknown;
        } else if (same(now.framebuffer, framebuffer)) {
            return;
        }
        driver.BindFramebuffer(target, framebuffer);
    }

    static void APIENTRY delete_framebuffers(GLsizei count, const GLuint* names) {
        unbind(&now.framebuffer, 1, count, names);
        driver.DeleteFramebuffers(count, names);
    }

    static uint32_t* switch_for(GLenum what) {
        switch (what) {
        case GL_BLEND: return &now.enabled[0];
        case GL_DEPTH_TEST: return &now.enabled[1];
        case GL_SCISSOR_TEST: return &now.enabled[2];
        case GL_CULL_FACE: return &now.enabled[3];
        default: return nullptr;
        }
    }

    static void APIENTRY enable(GLenum what) {
        uint32_t* known = switch_for(what);
        if (!known || !same(*known, 1u)) {
            driver.Enable(what);
        }
    }

    static void APIENTRY disable(GLenum what) {
        uint32_t* known = switch_for(what);
        if (!known || !same(*known, 0u)) {
            driver.Disable(what);
        }
    }

    static void APIENTRY blend_function(GLenum source, GLenum destination, GLenum source_alpha, GLenum destination_alpha) {
        if (now.blend[0] == source && now.blend[1] == destination && now.blend[2] == source_alpha && now.blend[3] == destination_alpha) {
            skipped++;
            return;
        }
        now.blend[0] = source;
        now.blend[1] = destination;
        now.blend[2] = source_alpha;
        now.blend[3] = destination_alpha;
        driver.BlendFuncSeparate(source, destination, source_alpha, destination_alpha);
    }

    static void APIENTRY blend_equation(GLenum color, GLenum alpha) {
        if (now.equation[0] == color && now.equation[1] == alpha) {
            skipped++;
            return;
        }
        now.equation[0] = color;
        now.equation[1] = alpha;
        driver.BlendEquationSeparate(color, alpha);
    }

    static void APIENTRY color_mask(GLboolean red, GLboolean green, GLboolean blue, GLboolean alpha) {
        uint32_t wanted = (red ? 1u : 0u) | (green ? 2u : 0u) | (blue ? 4u : 0u) | (alpha ? 8u : 0u);
        if (!same(now.color_mask, wanted)) {
            driver.ColorMask(red, green, blue, alpha);
        }
    }

    static void APIENTRY depth_function(GLenum function) {
        if (!same(now.depth_function, function)) {
            driver.DepthFunc(function);
        }
    }

    static void APIENTRY depth_mask(GLboolean write) {
        if (!same(now.depth_mask, write ? 1u : 0u)) {
            driver.DepthMask(write);
        }
    }

    static void APIENTRY cull_face(GLenum face) {
        if (!same(now.cull, face)) {
            driver.CullFace(face);
        }
    }

    static void APIENTRY viewport(GLint x, GLint y, GLsizei width, GLsizei height) {
        if (!same_box(now.viewport_known, now.viewport, x, y, width, height)) {
            driver.Viewport(x, y, width, height);
        }
    }

    static void APIENTRY scissor(GLint x, GLint y, GLsizei width, GLsizei height) {
        if (!same_box(now.scissor_known, now.scissor, x, y, width, height)) {
            driver.Scissor(x, y, width, height);
        }
    }
};

}
