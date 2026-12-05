#include "wp/gx_render.h"

#include "gx_render_common.h"
#include "wp/gx_state.h"

#include "wp/log.h"
#include "wp/memory.h"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>

#include <3ds.h>
#include <citro3d.h>

#include "wp_3ds_shader_shbin.h"

namespace wp::gx::render {

namespace {

struct Vertex {
    float position[4];
    float color[4];
    float uv[2];
};

struct Texture {
    C3D_Tex tex;
};

constexpr uint32_t kMaxTextureSide = 64;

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
uint16_t* g_staging = nullptr;
std::unordered_map<uint64_t, Texture> g_textures;
bool g_flush_textures = false;
std::unordered_set<uint32_t> g_copy_targets;
uint32_t g_uploads = 0;
constexpr uint32_t kMaxUploadsPerFrame = 6;
int g_env = -1;

void drop_textures() {
    for (auto& [key, texture] : g_textures) {
        C3D_TexDelete(&texture.tex);
    }
    g_textures.clear();
}

uint32_t fitted_side(uint32_t side) {
    uint32_t fitted = 8;
    while (fitted < side && fitted < kMaxTextureSide) {
        fitted <<= 1;
    }
    return fitted;
}

uint32_t morton(uint32_t x, uint32_t y) {
    return (x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) | ((x & 4) << 2) | ((y & 4) << 3);
}

GPU_TEXTURE_WRAP_PARAM wrap(uint32_t mode) {
    return mode == 1 ? GPU_REPEAT : mode == 2 ? GPU_MIRRORED_REPEAT : GPU_CLAMP_TO_EDGE;
}

C3D_Tex* texture_for(uint32_t map, bool& copied) {
    TextureRequest request = describe_texture(map);
    copied = g_copy_targets.count(request.address & kAddressMask) != 0;
    if (copied || !request.valid || !request.supported) {
        return nullptr;
    }
    SamplerParams params = sampler_params(map, false);
    uint64_t key = request.key ^ (static_cast<uint64_t>(params.wrap_s | (params.wrap_t << 2)) << 60);
    auto found = g_textures.find(key);
    if (found != g_textures.end()) {
        return &found->second.tex;
    }
    if (g_flush_textures || g_uploads >= kMaxUploadsPerFrame) {
        return nullptr;
    }
    g_uploads++;
    std::vector<std::vector<uint32_t>> levels = decode_levels(request);
    if (levels.empty() || levels[0].size() < static_cast<size_t>(request.width) * request.height) {
        return nullptr;
    }
    const std::vector<uint32_t>& pixels = levels[0];
    uint32_t width = fitted_side(request.width);
    uint32_t height = fitted_side(request.height);
    Texture texture;
    if (!C3D_TexInitVRAM(&texture.tex, static_cast<u16>(width), static_cast<u16>(height), GPU_RGBA4)) {
        g_flush_textures = true;
        return nullptr;
    }
    uint32_t tiles_per_row = width / 8;
    for (uint32_t y = 0; y < height; y++) {
        uint32_t source_y = y * request.height / height;
        uint32_t flipped = height - 1 - y;
        for (uint32_t x = 0; x < width; x++) {
            uint32_t source_x = x * request.width / width;
            uint32_t c = pixels[static_cast<size_t>(source_y) * request.width + source_x];
            uint16_t texel = static_cast<uint16_t>(((c >> 20) & 0xF) << 12 | ((c >> 12) & 0xF) << 8 | ((c >> 4) & 0xF) << 4 | ((c >> 28) & 0xF));
            uint32_t tile = (flipped / 8) * tiles_per_row + x / 8;
            g_staging[tile * 64 + morton(x & 7, flipped & 7)] = texel;
        }
    }
    GSPGPU_FlushDataCache(g_staging, width * height * 2);
    C3D_TexLoadImage(&texture.tex, g_staging, GPU_TEXFACE_2D, 0);
    C3D_TexSetFilter(&texture.tex, GPU_LINEAR, GPU_NEAREST);
    C3D_TexSetWrap(&texture.tex, wrap(params.wrap_s), wrap(params.wrap_t));
    return &g_textures.emplace(key, texture).first->second.tex;
}

void use_env(bool textured) {
    if (g_env == static_cast<int>(textured)) {
        return;
    }
    g_env = textured;
    C3D_TexEnv* env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    if (textured) {
        C3D_TexEnvSrc(env, C3D_Both, GPU_TEXTURE0, GPU_PRIMARY_COLOR);
        C3D_TexEnvFunc(env, C3D_Both, GPU_MODULATE);
    } else {
        C3D_TexEnvSrc(env, C3D_Both, GPU_PRIMARY_COLOR);
        C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
    }
}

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
    g_staging = static_cast<uint16_t*>(linearAlloc(kMaxTextureSide * kMaxTextureSide * 2));
    if (!g_target || !g_vertices || !g_staging) {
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
    AttrInfo_AddLoader(attributes, 2, GPU_FLOAT, 2);
    C3D_BufInfo* buffers = C3D_GetBufInfo();
    BufInfo_Init(buffers);
    BufInfo_Add(buffers, g_vertices, sizeof(Vertex), 3, 0x210);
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
        if (g_flush_textures) {
            drop_textures();
            g_flush_textures = false;
        }
        C3D_RenderTargetClear(g_target, C3D_CLEAR_ALL, 0x000000FF, 0xFFFFFF);
        C3D_FrameDrawOn(g_target);
        g_used = 0;
        g_uploads = 0;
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
    uint32_t order = bp_registers()[0x28];
    bool copied = false;
    C3D_Tex* texture = (order & 0x40) ? texture_for(order & 7, copied) : nullptr;
    if (copied) {
        return;
    }
    uint32_t coord = (order >> 3) & 7;
    Vertex* out = g_vertices + g_used;
    for (uint32_t i = 0; i < count; i++) {
        const ScreenVertex& in = vertices[i];
        float q = in.uv[coord][2] == 0.0f ? 1.0f : in.uv[coord][2];
        out[i] = {{in.x, in.y, in.z, in.w}, {in.color[0][0], in.color[0][1], in.color[0][2], in.color[0][3]}, {in.uv[coord][0] / q, in.uv[coord][1] / q}};
    }
    if (texture) {
        C3D_TexBind(0, texture);
    }
    use_env(texture != nullptr);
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

void copy_to_texture(uint32_t address, uint32_t, int, int, int, int, bool, uint32_t, bool, bool, bool, const CopyFilter&) {
    g_copy_targets.insert(address & kAddressMask);
}

void invalidate_textures() {
    g_flush_textures = true;
}

void clear(int, int, int, int) {}

}
