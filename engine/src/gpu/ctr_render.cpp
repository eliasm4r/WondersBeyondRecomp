#include "wp/gx_render.h"

#include "gx_render_common.h"
#include "wp/gx_state.h"

#include "wp/log.h"
#include "wp/memory.h"

#include <3ds.h>
#include <citro3d.h>

#include "wp_3ds_shader_shbin.h"

namespace wp::gx::render {

namespace {

struct Vertex {
    float position[4];
    float color[4];
};

constexpr uint32_t kMaxVertices = 24 * 1024;
constexpr uint32_t kDisplayTransfer = GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) |
                                      GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) |
                                      GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO);

bool g_ready = false;
bool g_failed = false;
bool g_in_frame = false;
C3D_RenderTarget* g_target = nullptr;
DVLB_s* g_shader_binary = nullptr;
shaderProgram_s g_program;
Vertex* g_vertices = nullptr;
uint32_t g_used = 0;
uint32_t g_batches = 0;
uint32_t g_vertex_count = 0;

bool ready() {
    if (g_ready || g_failed) {
        return g_ready;
    }
    gfxInitDefault();
    if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE)) {
        log::write("video", "citro3d could not start");
        g_failed = true;
        return false;
    }
    g_target = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
    g_vertices = static_cast<Vertex*>(linearAlloc(sizeof(Vertex) * kMaxVertices));
    if (!g_target || !g_vertices) {
        log::write("video", "no linear memory for the 3DS renderer");
        g_failed = true;
        return false;
    }
    C3D_RenderTargetSetOutput(g_target, GFX_TOP, GFX_LEFT, kDisplayTransfer);
    g_shader_binary = DVLB_ParseFile(const_cast<u32*>(reinterpret_cast<const u32*>(wp_3ds_shader_shbin)), wp_3ds_shader_shbin_size);
    shaderProgramInit(&g_program);
    shaderProgramSetVsh(&g_program, &g_shader_binary->DVLE[0]);
    C3D_BindProgram(&g_program);
    C3D_AttrInfo* attributes = C3D_GetAttrInfo();
    AttrInfo_Init(attributes);
    AttrInfo_AddLoader(attributes, 0, GPU_FLOAT, 4);
    AttrInfo_AddLoader(attributes, 1, GPU_FLOAT, 4);
    C3D_BufInfo* buffers = C3D_GetBufInfo();
    BufInfo_Init(buffers);
    BufInfo_Add(buffers, g_vertices, sizeof(Vertex), 2, 0x10);
    C3D_TexEnv* env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc(env, C3D_Both, GPU_PRIMARY_COLOR);
    C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
    C3D_CullFace(GPU_CULL_NONE);
    log::write("video", "3DS renderer ready, %lu KB of linear memory left", static_cast<unsigned long>(linearSpaceFree() >> 10));
    g_ready = true;
    return true;
}

GPU_BLENDFACTOR factor(BlendFactor value) {
    switch (value) {
    case BlendFactor::Zero:
        return GPU_ZERO;
    case BlendFactor::One:
        return GPU_ONE;
    case BlendFactor::SourceColor:
    case BlendFactor::TevColor:
        return GPU_SRC_COLOR;
    case BlendFactor::InverseSourceColor:
        return GPU_ONE_MINUS_SRC_COLOR;
    case BlendFactor::SourceAlpha:
    case BlendFactor::TevAlpha:
        return GPU_SRC_ALPHA;
    case BlendFactor::InverseSourceAlpha:
    case BlendFactor::InverseTevAlpha:
        return GPU_ONE_MINUS_SRC_ALPHA;
    case BlendFactor::DestinationColor:
        return GPU_DST_COLOR;
    case BlendFactor::InverseDestinationColor:
        return GPU_ONE_MINUS_DST_COLOR;
    case BlendFactor::DestinationAlpha:
        return GPU_DST_ALPHA;
    case BlendFactor::InverseDestinationAlpha:
        return GPU_ONE_MINUS_DST_ALPHA;
    }
    return GPU_ONE;
}

GPU_BLENDEQUATION equation(BlendOperation operation) {
    switch (operation) {
    case BlendOperation::Subtract:
        return GPU_BLEND_SUBTRACT;
    case BlendOperation::ReverseSubtract:
        return GPU_BLEND_REVERSE_SUBTRACT;
    default:
        return GPU_BLEND_ADD;
    }
}

void apply_state() {
    static constexpr GPU_TESTFUNC kTests[8] = {GPU_NEVER, GPU_LESS, GPU_EQUAL, GPU_LEQUAL, GPU_GREATER, GPU_NOTEQUAL, GPU_GEQUAL, GPU_ALWAYS};
    static uint32_t depth_word = ~0u;
    static uint32_t blend_word = ~0u;
    const uint32_t* bp = bp_registers();
    uint32_t depth = bp[0x40] & 0x1F;
    if (depth != depth_word) {
        depth_word = depth;
        C3D_DepthTest((depth & 1) != 0, kTests[(depth >> 1) & 7], (depth & 0x10) ? GPU_WRITE_ALL : GPU_WRITE_COLOR);
    }
    uint32_t blend_mode = bp[0x41] & 0xFFFF;
    if (blend_mode != blend_word) {
        blend_word = blend_mode;
        BlendState blend = blend_state(blend_mode, true, false, true);
        if (blend.enable) {
            C3D_AlphaBlend(equation(blend.operation), equation(blend.alpha_operation), factor(blend.source), factor(blend.destination),
                           factor(blend.source_alpha), factor(blend.destination_alpha));
        } else {
            C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
        }
    }
}

bool begin_frame() {
    if (!ready()) {
        return false;
    }
    if (!g_in_frame) {
        C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
        C3D_RenderTargetClear(g_target, C3D_CLEAR_ALL, 0x000000FF, 0xFFFFFF);
        C3D_FrameDrawOn(g_target);
        g_used = 0;
        g_in_frame = true;
    }
    return true;
}

}

bool guest_range_valid(uint32_t address, size_t size) {
    return static_cast<size_t>(offset(address)) + size <= kPhysicalSize;
}

void take_statistics(uint32_t& batches, uint32_t& vertices, double& seconds) {
    batches = g_batches;
    vertices = g_vertex_count;
    seconds = 0.0;
    g_batches = 0;
    g_vertex_count = 0;
}

void take_copy_statistics(uint32_t& write_backs, double& wait_seconds) {
    write_backs = 0;
    wait_seconds = 0.0;
}

void finish_copies() {}

const char* api_name() {
    return "citro3d";
}

int auto_scale() {
    return 1;
}

bool interpolating() {
    return false;
}

bool transforms_vertices() {
    return false;
}

bool begin_run(const VertexRun&, uint8_t**, uint16_t**) {
    return false;
}

bool keep_run(const VertexRun&, const uint8_t*, const uint16_t*, KeptRun&, bool) {
    return false;
}

bool draw_kept(const VertexRun&, const KeptRun&) {
    return false;
}

void reset_kept() {}

void finish_frame() {}

Canvas canvas() {
    return {};
}

Canvas shared_canvas() {
    return {};
}

void set_canvas_kind(int) {}

bool canvas_copy(uint32_t) {
    return false;
}

int64_t service_presents() {
    return -1;
}

uint32_t take_interpolated_frames() {
    return 0;
}

uint32_t take_late_frames() {
    return 0;
}

GpuFigures gpu_figures() {
    return {};
}

void draw(const ScreenVertex* vertices, uint32_t count, const DrawSource*) {
    g_batches++;
    g_vertex_count += count;
    if (count == 0 || !begin_frame() || g_used + count > kMaxVertices) {
        return;
    }
    Vertex* out = g_vertices + g_used;
    for (uint32_t i = 0; i < count; i++) {
        const ScreenVertex& in = vertices[i];
        out[i] = {{in.x, in.y, in.z, in.w}, {in.color[0][0], in.color[0][1], in.color[0][2], in.color[0][3]}};
    }
    GSPGPU_FlushDataCache(out, sizeof(Vertex) * count);
    apply_state();
    C3D_DrawArrays(GPU_TRIANGLES, static_cast<int>(g_used), static_cast<int>(count));
    g_used += count;
}

void copy_to_framebuffer(int, int, int, int, bool, const CopyFilter&) {}

bool present_frame(void*, double) {
    if (g_in_frame) {
        C3D_FrameEnd(0);
        g_in_frame = false;
    }
    return true;
}

bool read_frame(std::vector<uint32_t>&, uint32_t&, uint32_t&) {
    return false;
}

void dump_copies(const char*) {}

void copy_to_texture(uint32_t, uint32_t, int, int, int, int, bool, uint32_t, bool, bool, bool, const CopyFilter&) {}

void invalidate_textures() {}

void clear(int, int, int, int) {}

}
