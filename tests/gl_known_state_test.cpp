// Runs the same random OpenGL calls straight and through KnownState, on a small model of OpenGL that keeps the state and
// the rules for deleted names, and compares the state after every call.
//
// g++ -std=c++20 -Iengine/src/gpu tests/gl_known_state_test.cpp -o /tmp/gl_known_state_test && /tmp/gl_known_state_test
#include <cstdio>
#include <cstring>
#include <random>

using GLenum = unsigned; using GLuint = unsigned; using GLint = int; using GLsizei = int; using GLboolean = unsigned char;
#define APIENTRY
constexpr GLenum GL_TEXTURE0 = 0x84C0, GL_TEXTURE_2D = 0x0DE1, GL_TEXTURE_BUFFER = 0x8C2A, GL_FRAMEBUFFER = 0x8D40, GL_READ_FRAMEBUFFER = 0x8CA8, GL_BLEND = 0x0BE2,
                 GL_DEPTH_TEST = 0x0B71, GL_SCISSOR_TEST = 0x0C11, GL_CULL_FACE = 0x0B44, GL_DITHER = 0x0BD0;
#include "gl_known_state.h"

struct Model {
    GLenum unit = 0;
    GLuint pictures[16] = {}, buffers[16] = {}, samplers[16] = {};
    GLuint program = 0, layout = 0, draw = 0, read = 0;
    unsigned enabled[5] = {}, blend[4] = {}, equation[2] = {}, colors = 0, depth_write = 0, depth_function = 0, cull = 0;
    int viewport[4] = {}, scissor[4] = {};
    unsigned respecified = 0; // Which texture an upload goes to depends on the unit and what is bound there.
};
Model* g_model;
unsigned long g_calls;

struct Gl {
    void (*ActiveTexture)(GLenum); void (*BindTexture)(GLenum, GLuint); void (*DeleteTextures)(GLsizei, const GLuint*); void (*BindSampler)(GLuint, GLuint);
    void (*DeleteSamplers)(GLsizei, const GLuint*); void (*UseProgram)(GLuint); void (*BindVertexArray)(GLuint); void (*BindFramebuffer)(GLenum, GLuint);
    void (*DeleteFramebuffers)(GLsizei, const GLuint*); void (*Enable)(GLenum); void (*Disable)(GLenum); void (*BlendFuncSeparate)(GLenum, GLenum, GLenum, GLenum);
    void (*BlendEquationSeparate)(GLenum, GLenum); void (*ColorMask)(GLboolean, GLboolean, GLboolean, GLboolean); void (*DepthFunc)(GLenum); void (*DepthMask)(GLboolean);
    void (*CullFace)(GLenum); void (*Viewport)(GLint, GLint, GLsizei, GLsizei); void (*Scissor)(GLint, GLint, GLsizei, GLsizei);
};
void drop(GLuint* bound, int count, GLsizei n, const GLuint* names) { for (int i = 0; i < n; i++) for (int k = 0; k < count; k++) if (names[i] && bound[k] == names[i]) bound[k] = 0; }
int slot(GLenum w) { return w == GL_BLEND ? 0 : w == GL_DEPTH_TEST ? 1 : w == GL_SCISSOR_TEST ? 2 : w == GL_CULL_FACE ? 3 : 4; }
Gl model() {
    Gl t;
    t.ActiveTexture = [](GLenum u) { g_calls++; g_model->unit = u - GL_TEXTURE0; };
    t.BindTexture = [](GLenum w, GLuint n) { g_calls++; (w == GL_TEXTURE_2D ? g_model->pictures : g_model->buffers)[g_model->unit] = n; };
    t.DeleteTextures = [](GLsizei n, const GLuint* x) { drop(g_model->pictures, 16, n, x); drop(g_model->buffers, 16, n, x); };
    t.BindSampler = [](GLuint u, GLuint n) { g_calls++; g_model->samplers[u] = n; };
    t.DeleteSamplers = [](GLsizei n, const GLuint* x) { drop(g_model->samplers, 16, n, x); };
    t.UseProgram = [](GLuint n) { g_calls++; g_model->program = n; };
    t.BindVertexArray = [](GLuint n) { g_calls++; g_model->layout = n; };
    t.BindFramebuffer = [](GLenum w, GLuint n) { g_calls++; g_model->read = n; if (w == GL_FRAMEBUFFER) g_model->draw = n; };
    t.DeleteFramebuffers = [](GLsizei n, const GLuint* x) { drop(&g_model->read, 1, n, x); drop(&g_model->draw, 1, n, x); };
    t.Enable = [](GLenum w) { g_calls++; g_model->enabled[slot(w)] = 1; };
    t.Disable = [](GLenum w) { g_calls++; g_model->enabled[slot(w)] = 0; };
    t.BlendFuncSeparate = [](GLenum a, GLenum b, GLenum c, GLenum d) { g_calls++; g_model->blend[0] = a; g_model->blend[1] = b; g_model->blend[2] = c; g_model->blend[3] = d; };
    t.BlendEquationSeparate = [](GLenum a, GLenum b) { g_calls++; g_model->equation[0] = a; g_model->equation[1] = b; };
    t.ColorMask = [](GLboolean r, GLboolean g, GLboolean b, GLboolean a) { g_calls++; g_model->colors = r | g << 1 | b << 2 | a << 3; };
    t.DepthFunc = [](GLenum f) { g_calls++; g_model->depth_function = f; };
    t.DepthMask = [](GLboolean w) { g_calls++; g_model->depth_write = w; };
    t.CullFace = [](GLenum f) { g_calls++; g_model->cull = f; };
    t.Viewport = [](GLint x, GLint y, GLsizei w, GLsizei h) { g_calls++; int v[4] = {x, y, w, h}; std::memcpy(g_model->viewport, v, sizeof v); };
    t.Scissor = [](GLint x, GLint y, GLsizei w, GLsizei h) { g_calls++; int v[4] = {x, y, w, h}; std::memcpy(g_model->scissor, v, sizeof v); };
    return t;
}

int main() {
    using Known = wp::gx::render::KnownState<Gl>;
    std::mt19937 random(7);
    Model straight, filtered;
    Gl direct = model(), front = model();
    // The filter starts in the middle of a program that has already set some state.
    straight.unit = filtered.unit = 3; straight.pictures[3] = filtered.pictures[3] = 2; straight.enabled[0] = filtered.enabled[0] = 1;
    Known::install(front);
    unsigned long calls[2] = {}, wrong = 0;
    for (long step = 0; step < 20000000; step++) {
        unsigned what = random() % 23, a = random(), b = random() % 4, c = random() % 3;
        for (int side = 0; side < 2; side++) {
            Gl& t = side ? front : direct; g_model = side ? &filtered : &straight; g_calls = 0;
            GLuint names[2] = {b, c + 1};
            switch (what) {
            case 0: t.ActiveTexture(GL_TEXTURE0 + a % 16); break;
            case 1: t.BindTexture(GL_TEXTURE_2D, b); break;
            case 2: t.BindTexture(GL_TEXTURE_BUFFER, b); break;
            case 3: if (a % 8 == 0) t.DeleteTextures(1 + a / 8 % 2, names); break;
            case 4: t.BindSampler(a % 16, b); break;
            case 5: if (a % 8 == 0) t.DeleteSamplers(2, names); break;
            case 6: t.UseProgram(b); break;
            case 7: t.BindVertexArray(b); break;
            case 8: t.BindFramebuffer(a % 4 ? GL_FRAMEBUFFER : GL_READ_FRAMEBUFFER, b); break;
            case 9: if (a % 8 == 0) t.DeleteFramebuffers(2, names); break;
            case 10: { GLenum w[] = {GL_BLEND, GL_DEPTH_TEST, GL_SCISSOR_TEST, GL_CULL_FACE, GL_DITHER}; if (b & 1) t.Enable(w[a % 5]); else t.Disable(w[a % 5]); break; }
            case 11: t.BlendFuncSeparate(b, c, a % 2, 1); break;
            case 12: t.BlendEquationSeparate(b, c); break;
            case 13: t.ColorMask(a & 1, a & 1, a & 1, a >> 1 & 1); break;
            case 14: t.DepthFunc(b); break;
            case 15: t.DepthMask(b & 1); break;
            case 16: t.CullFace(b); break;
            case 17: t.Viewport(0, b, c, 5); break;
            case 18: t.Scissor(b, c, a % 2, 5); break;
            case 19: g_model->respecified = g_model->respecified * 31 + g_model->pictures[g_model->unit]; break;
            default: // As the renderer binds textures.
                if (!side || !Known::has_texture(a % 16, GL_TEXTURE_2D, b)) { t.ActiveTexture(GL_TEXTURE0 + a % 16); t.BindTexture(GL_TEXTURE_2D, b); }
                t.ActiveTexture(GL_TEXTURE0 + c); // The renderer always selects the unit before it works on a texture.
            }
            calls[side] += g_calls;
        }
        if (std::memcmp(&straight, &filtered, sizeof straight) != 0) {
            if (wrong++ < 5) std::printf("state differs after call %u at step %ld\n", what, step);
            filtered = straight;
        }
    }
    std::printf("20 million calls: %lu differences; %lu calls straight, %lu through the filter\n", wrong, calls[0], calls[1]);
    return wrong != 0;
}
