#include "wp/gx_render.h"

#include "gx_render_common.h"
#include "wp/gx_state.h"

#include "wp/log.h"
#include "wp/memory.h"
#include "wp/native_movie.h"
#include "wp/screenshot.h"

#include <algorithm>
#include <cmath>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <unordered_set>

#include <3ds.h>
#include <citro3d.h>

#include "wp_3ds_model_shader_shbin.h"
#include "wp_3ds_raw_shader_shbin.h"
#include "wp_3ds_shader_shbin.h"

namespace wp::gx::render {

void use_mode(bool raw);

namespace {

struct Vertex {
    float position[4];
    float color[4];
    float uv[3][2];
};

struct Texture {
    C3D_Tex tex;
    uint32_t used = 0;
};

constexpr uint32_t kMaxTextureSide = 128;
constexpr uint32_t kMaxGrayTextureSide = 256;
constexpr size_t kStagingBytes = 2u << 20;

constexpr uint32_t kMaxVertices = 8 * 1024;
constexpr uint32_t kDisplayTransfer = GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) |
                                      GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) |
                                      GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO);

bool g_ready = false;
bool g_failed = false;
bool g_in_frame = false;
C3D_RenderTarget* g_target = nullptr;
C3D_RenderTarget* g_bottom = nullptr;
constexpr uint32_t kBottomColor = 0x12305AFF;
struct ViewShape {
    bool bottom;
    float x;
    float y;
    float scale;
    float place_x;
    float place_y;
    int first_row;
    int last_row;
};
constexpr ViewShape kViews[kViewCount] = {
    {false, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0, 240},     {true, 0.67f, -0.533f, 1.9f, -0.469f, -0.175f, 48, 222}, {false, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0, 176},
    {false, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 203, 240}, {true, -0.069f, 0.136f, 0.88f, 0.0f, 0.0f, 0, 240},     {true, -0.011f, 0.0f, 1.0f, 0.0f, 0.0f, 0, 240}};
constexpr float kBottomStretch = 400.0f / 320.0f;
constexpr uint32_t kPictureAcross = 256;
constexpr uint32_t kPictureAlong = 512;
constexpr uint32_t kBlur = 8;
constexpr uint32_t kPictureIdleFrames = 2;
constexpr float kFadeDepth = -29999.0f;
constexpr uint32_t kWritesColor = 8;
uint32_t g_view = kTopView;
C3D_Tex g_pictures[2]{};
std::atomic<int> g_picture{-1};
std::atomic<uint32_t> g_picture_frame{0};
uint8_t g_fade[4] = {};
bool g_top_painted = false;
C3D_Tex g_frozen{};
C3D_Tex g_blurred{};
bool g_have_frozen = false;
std::atomic<bool> g_freeze{false};
uint32_t g_views_drawn = 0;
uint32_t g_views_before = 0;

void make_pictures();

DVLB_s* g_shader_binary = nullptr;
shaderProgram_s g_program;
Vertex* g_vertices = nullptr;
uint32_t g_used = 0;
uint32_t g_flushed = 0;
bool g_texture_copied = false;
uint32_t g_batches = 0;
uint32_t g_vertex_count = 0;
uint8_t* g_staging = nullptr;
size_t g_staging_used = 0;
std::unordered_map<uint64_t, Texture> g_textures;
bool g_flush_textures = false;
std::unordered_set<uint32_t> g_copy_targets;

struct CopyTexture {
    C3D_Tex tex;
    float u0, v0, u1, v1;
    uint32_t used;
    uint32_t rows;
};

constexpr size_t kMaxCopyTextures = 48;
constexpr uint32_t kCopyIdleFrames = 60;
std::unordered_map<uint32_t, CopyTexture> g_copy_textures;
uint32_t g_uploads = 0;
uint32_t g_frame = 0;
uint32_t g_clear_color = 0x000000FF;
uint32_t g_clear_depth = 0xFFFFFF;
constexpr uint32_t kMaxUploadsPerFrame = 48;
uint64_t g_env_key = ~0ull;
int g_view_y = 0;
int g_view_height = 456;
int g_next_view_y = 0;
int g_next_view_height = 456;

float view_x(float efb_x) {
    return 2.0f * efb_x / kEfbWidth - 1.0f;
}

float view_y(float efb_y) {
    return 1.0f - 2.0f * (efb_y - g_view_y) / g_view_height;
}

enum class Kind { Zero, One, Previous, Buffer, Texture0, Texture1, Texture2, Raster, Constant };

struct Input {
    Kind kind = Kind::Zero;
    bool alpha = false;
    uint32_t constant = 0;
    int channel = -1;
};

struct Part {
    GPU_TEVSRC source[3] = {GPU_PREVIOUS, GPU_PREVIOUS, GPU_PREVIOUS};
    int operand[3] = {0, 0, 0};
    GPU_COMBINEFUNC func = GPU_REPLACE;
    GPU_TEVSCALE scale = GPU_TEVSCALE_1;
};

struct Translation {
    uint32_t stages = 0;
    int units[3] = {-1, -1, -1};
    uint32_t coords[3] = {0, 0, 0};
    uint32_t channel = 0;
};

Translation g_translation;
C3D_Tex* g_bound[3] = {nullptr, nullptr, nullptr};

void unbind(const C3D_Tex* tex) {
    for (C3D_Tex*& bound : g_bound) {
        if (bound == tex) {
            bound = nullptr;
        }
    }
}
int g_pending_start = 0;
uint32_t g_queued = 0;
int g_pending_count = 0;
uint32_t g_pending_state = 0;

constexpr uint32_t kMaxRawVertices = 48 * 1024;
constexpr uint32_t kMaxRawIndices = 3 * kMaxRawVertices;
constexpr uint32_t kRawUniforms = 28;
DVLB_s* g_raw_binary = nullptr;
shaderProgram_s g_raw_program;
C3D_AttrInfo g_attributes;
C3D_AttrInfo g_raw_attributes;
C3D_BufInfo g_buffers;
C3D_BufInfo g_raw_buffers;
bool g_raw_mode = false;
RawVertex* g_raw = nullptr;
uint16_t* g_raw_indices = nullptr;
uint32_t g_raw_used = 0;
uint32_t g_raw_flushed = 0;
uint32_t g_index_used = 0;
uint32_t g_index_flushed = 0;
const uint16_t* g_raw_pending_start = nullptr;
constexpr size_t kMeshPoolBytes = size_t{20} << 20;
uint8_t* g_mesh_pool = nullptr;
size_t g_mesh_used = 0;
uint32_t g_mesh_generation = 1;
const uint8_t* g_mesh_bound = nullptr;
DVLB_s* g_model_binary = nullptr;
shaderProgram_s g_model_program;
bool g_model_mode = false;
int g_model_rows = 0;
int g_model_units = 0;
int g_model_bones = 0;
int g_model_lights = 0;
int g_model_ambient = 0;
int g_model_pick = 0;
int g_model_posed = 0;
int g_model_lit = 0;
uint32_t g_raw_pending_count = 0;
uint32_t g_raw_pending_state = 0;
uint32_t g_cull = 0;
int g_uniform_location = 0;
int g_units_location = 4;
float g_uniforms[kRawUniforms][4];
bool g_uniforms_valid = false;

void flush_pending() {
    if (g_pending_count) {
        C3D_DrawArrays(GPU_TRIANGLES, g_pending_start, g_pending_count);
        g_pending_count = 0;
    }
    if (g_raw_pending_count) {
        C3D_DrawElements(GPU_TRIANGLES, static_cast<int>(g_raw_pending_count), C3D_UNSIGNED_SHORT, g_raw_pending_start);
        g_raw_pending_count = 0;
    }
}

void reset_raw() {
    g_raw_used = 0;
    g_raw_flushed = 0;
    g_index_used = 0;
    g_index_flushed = 0;
}

uint32_t clamp8(int32_t value) {
    return static_cast<uint32_t>(std::clamp<int32_t>(value, 0, 255));
}

int32_t signed11(uint32_t value) {
    int32_t v = static_cast<int32_t>(value & 0x7FF);
    return (v & 0x400) ? v - 0x800 : v;
}

void register_value(const uint32_t* words, uint32_t index, uint32_t rgba[4]) {
    uint32_t ra = words[2 * index];
    uint32_t bg = words[2 * index + 1];
    rgba[0] = clamp8(signed11(ra));
    rgba[3] = clamp8(signed11(ra >> 12));
    rgba[2] = clamp8(signed11(bg));
    rgba[1] = clamp8(signed11(bg >> 12));
}

uint32_t splat(uint32_t value) {
    return value | (value << 8) | (value << 16) | (value << 24);
}

Input constant_input(uint32_t value) {
    Input input;
    input.kind = Kind::Constant;
    input.constant = value;
    return input;
}

Input kind_input(Kind kind, bool alpha) {
    Input input;
    input.kind = kind;
    input.alpha = alpha;
    return input;
}

GPU_TEVSRC source_of(const Input& input, uint32_t& constant, bool& constant_used) {
    switch (input.kind) {
    case Kind::Previous:
        return GPU_PREVIOUS;
    case Kind::Buffer:
        return GPU_PREVIOUS_BUFFER;
    case Kind::Texture0:
        return GPU_TEXTURE0;
    case Kind::Texture1:
        return GPU_TEXTURE1;
    case Kind::Texture2:
        return GPU_TEXTURE2;
    case Kind::Raster:
        return GPU_PRIMARY_COLOR;
    default:
        if (!constant_used) {
            constant = input.kind == Kind::One ? 0xFFFFFFFFu : input.kind == Kind::Zero ? 0u : input.constant;
            constant_used = true;
        }
        return GPU_CONSTANT;
    }
}

bool is_zero(const Input& x) {
    return x.kind == Kind::Zero || (x.kind == Kind::Constant && x.constant == 0);
}

bool is_one(const Input& x) {
    return x.kind == Kind::One || (x.kind == Kind::Constant && x.constant == 0xFFFFFFFFu);
}

uint32_t g_intensity[3] = {0, 0, 0};

int texture_operand(const Input& input, int operand, bool alpha) {
    int unit = input.kind == Kind::Texture0 ? 0 : input.kind == Kind::Texture1 ? 1 : input.kind == Kind::Texture2 ? 2 : -1;
    const uint32_t gray = unit < 0 ? 0 : g_intensity[unit];
    bool inverted = (operand & 1) != 0;
    if (input.channel >= 0 && (unit >= 0 || input.kind == Kind::Raster)) {
        static constexpr int kAlphaFrom[4] = {GPU_TEVOP_A_SRC_R, GPU_TEVOP_A_SRC_G, GPU_TEVOP_A_SRC_B, GPU_TEVOP_A_SRC_ALPHA};
        static constexpr int kColorFrom[4] = {GPU_TEVOP_RGB_SRC_R, GPU_TEVOP_RGB_SRC_G, GPU_TEVOP_RGB_SRC_B, GPU_TEVOP_RGB_SRC_ALPHA};
        const int channel = gray == 1 || (gray == 2 && input.channel < 3) ? 0 : input.channel;
        return (alpha ? kAlphaFrom : kColorFrom)[channel] | static_cast<int>(inverted);
    }
    if (gray == 0) {
        return operand;
    }
    if (alpha) {
        if (g_intensity[unit] == 2) {
            return operand;
        }
        return inverted ? GPU_TEVOP_A_ONE_MINUS_SRC_R : GPU_TEVOP_A_SRC_R;
    }
    if (g_intensity[unit] == 2 && (operand == GPU_TEVOP_RGB_SRC_ALPHA || operand == GPU_TEVOP_RGB_ONE_MINUS_SRC_ALPHA)) {
        return operand;
    }
    return inverted ? GPU_TEVOP_RGB_ONE_MINUS_SRC_R : GPU_TEVOP_RGB_SRC_R;
}

Part build_part(const Input& a, const Input& b, const Input& c, const Input& d, uint32_t control, bool alpha, uint32_t& constant, bool& constant_used) {
    Part part;
    uint32_t bias = (control >> 16) & 3;
    uint32_t scale = (control >> 20) & 3;
    bool subtract = ((control >> 18) & 1) != 0;
    part.scale = scale == 1 ? GPU_TEVSCALE_2 : scale == 2 ? GPU_TEVSCALE_4 : GPU_TEVSCALE_1;
    Input sources[3];
    bool inverted[3] = {false, false, false};
    uint32_t used = 1;
    bool has_d = !is_zero(d);
    if (bias == 3) {
        sources[0] = d;
        part.func = GPU_REPLACE;
    } else if (is_zero(c) || is_one(c) || (is_zero(a) && is_zero(b))) {
        const Input& x = is_one(c) ? b : a;
        if (is_zero(c) ? is_zero(a) : is_zero(x)) {
            sources[0] = d;
            part.func = GPU_REPLACE;
        } else if (has_d) {
            sources[0] = subtract ? d : x;
            sources[1] = subtract ? x : d;
            used = 2;
            part.func = subtract ? GPU_SUBTRACT : (bias == 2 ? GPU_ADD_SIGNED : GPU_ADD);
        } else {
            sources[0] = x;
            part.func = GPU_REPLACE;
        }
    } else if (is_zero(a) || is_zero(b)) {
        sources[0] = is_zero(a) ? b : a;
        sources[1] = c;
        inverted[1] = is_zero(b);
        used = 2;
        part.func = GPU_MODULATE;
        if (has_d && !subtract) {
            sources[2] = d;
            used = 3;
            part.func = GPU_MULTIPLY_ADD;
        }
    } else {
        sources[0] = b;
        sources[1] = a;
        sources[2] = c;
        used = 3;
        part.func = GPU_INTERPOLATE;
    }
    for (uint32_t i = 0; i < 3; i++) {
        uint32_t from = i < used ? i : 0;
        const Input& input = sources[from];
        bool invert = inverted[from];
        part.source[i] = source_of(input, constant, constant_used);
        if (alpha) {
            part.operand[i] = invert ? GPU_TEVOP_A_ONE_MINUS_SRC_ALPHA : GPU_TEVOP_A_SRC_ALPHA;
        } else if (input.alpha) {
            part.operand[i] = invert ? GPU_TEVOP_RGB_ONE_MINUS_SRC_ALPHA : GPU_TEVOP_RGB_SRC_ALPHA;
        } else {
            part.operand[i] = invert ? GPU_TEVOP_RGB_ONE_MINUS_SRC_COLOR : GPU_TEVOP_RGB_SRC_COLOR;
        }
        part.operand[i] = texture_operand(input, part.operand[i], alpha);
    }
    return part;
}

struct SharedMaps {
    uint8_t first[8];
};

SharedMaps shared_maps() {
    const uint32_t* bp = bp_registers();
    const uint32_t stages = ((bp[0x00] >> 10) & 15) + 1;
    SharedMaps shared;
    uint32_t used = 0;
    for (uint32_t i = 0; i < stages; i++) {
        const uint32_t order = bp[0x28 + i / 2] >> (12 * (i & 1));
        used |= order & 0x40 ? 1u << (order & 7) : 0;
    }
    const bool crowded = __builtin_popcount(used) > 3;
    auto same_image = [&](uint32_t a, uint32_t b) {
        auto at = [](uint32_t base, uint32_t map) { return map < 4 ? base + map : base + 0x20 + map - 4; };
        return bp[at(0x88, a)] == bp[at(0x88, b)] && bp[at(0x94, a)] == bp[at(0x94, b)];
    };
    for (uint32_t map = 0; map < 8; map++) {
        shared.first[map] = static_cast<uint8_t>(map);
        for (uint32_t earlier = 0; crowded && (used >> map & 1) && earlier < map; earlier++) {
            if ((used >> earlier & 1) && same_image(earlier, map)) {
                shared.first[map] = static_cast<uint8_t>(earlier);
                break;
            }
        }
    }
    return shared;
}

bool alpha_matters() {
    const uint32_t* bp = bp_registers();
    return (bp[0x41] & 0x803) != 0 || (bp[0x43] & 7) == 1 || (bp[0xF3] >> 16 & 0xFF) != 0x3F;
}

uint32_t added_maps(const SharedMaps& shared, uint32_t& used) {
    const uint32_t* bp = bp_registers();
    const uint32_t stages = ((bp[0x00] >> 10) & 15) + 1;
    uint32_t needed = 0;
    uint32_t written = 0;
    const bool transparent = alpha_matters();
    used = 0;
    for (uint32_t i = 0; i < stages; i++) {
        const uint32_t order = bp[0x28 + i / 2] >> (12 * (i & 1));
        const uint32_t ce = bp[0xC0 + 2 * i];
        const uint32_t added = ce & 15;
        bool sampled = false;
        bool layered = false;
        for (uint32_t shift = 4; shift < 16; shift += 4) {
            const uint32_t from = ce >> shift & 15;
            sampled = sampled || from == 8 || from == 9;
            layered = layered || from == 10 || from == 11 || (from < 8 && (written >> (from >> 1) & 1));
        }
        if (order & 0x40) {
            const uint32_t map = 1u << shared.first[order & 7];
            const uint32_t ae = bp[0xC1 + 2 * i];
            const bool masks = transparent && ((ae >> 4 & 7) == 4 || (ae >> 7 & 7) == 4 || (ae >> 10 & 7) == 4 || (ae >> 13 & 7) == 4);
            const bool detail = masks ? false : sampled ? added < 8 && !layered : (added == 8 || added == 9) && (ce & 0xFFF0) != 0xFFF0 && layered;
            used |= map;
            needed |= detail ? 0 : map;
        }
        written |= 1u << (ce >> 22 & 3);
    }
    return used & ~needed;
}

void find_units(int units[3]) {
    const uint32_t* bp = bp_registers();
    const uint32_t stages = ((bp[0x00] >> 10) & 15) + 1;
    const SharedMaps shared = shared_maps();
    uint32_t used = 0;
    uint32_t later = added_maps(shared, used);
    if (__builtin_popcount(used) <= 3) {
        later = 0;
    }
    units[0] = units[1] = units[2] = -1;
    int count = 0;
    for (const bool detail : {false, true}) {
        for (uint32_t i = 0; i < stages && count < 3; i++) {
            const uint32_t order = bp[0x28 + i / 2] >> (12 * (i & 1));
            const int map = shared.first[order & 7];
            if ((order & 0x40) && (later >> map & 1) == detail && map != units[0] && map != units[1]) {
                units[count++] = map;
            }
        }
    }
}

bool g_shading = false;

int find_shade(uint32_t& coord) {
    const uint32_t* bp = bp_registers();
    const uint32_t last = (bp[0x00] >> 10) & 15;
    const uint32_t order = bp[0x28 + last / 2] >> (12 * (last & 1));
    constexpr uint32_t kDarken = 0x080F9F;
    if (!(order & 0x40) || (bp[0xC0 + 2 * last] & 0xFFFFFF) != kDarken || (bp[0x41] & 1) || (bp[0x40] & 0x11) != 0x11) {
        return -1;
    }
    const int map = shared_maps().first[order & 7];
    int units[3];
    find_units(units);
    coord = (order >> 3) & 7;
    return units[2] < 0 || map == units[0] || map == units[1] || map == units[2] ? -1 : map;
}

void shade_combiners(int map, uint32_t coord) {
    flush_pending();
    for (int i = 0; i < 6; i++) {
        C3D_TexEnvInit(C3D_GetTexEnv(i));
    }
    C3D_TexEnv* env = C3D_GetTexEnv(0);
    C3D_TexEnvSrc(env, C3D_RGB, GPU_CONSTANT, GPU_CONSTANT, GPU_CONSTANT);
    C3D_TexEnvSrc(env, C3D_Alpha, GPU_TEXTURE0, GPU_TEXTURE0, GPU_TEXTURE0);
    C3D_TexEnvOpAlpha(env, g_intensity[0] == 1 ? GPU_TEVOP_A_SRC_R : GPU_TEVOP_A_SRC_ALPHA, GPU_TEVOP_A_SRC_ALPHA, GPU_TEVOP_A_SRC_ALPHA);
    C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
    C3D_TexEnvColor(env, 0);
    C3D_TexEnvBufUpdate(C3D_Both, 0);
    C3D_AlphaTest(false, GPU_ALWAYS, 0);
    g_translation = Translation{};
    g_translation.stages = 1;
    g_translation.units[0] = map;
    g_translation.coords[0] = coord;
    g_translation.coords[1] = g_translation.coords[2] = 7;
}

void video_combiners() {
    struct Step {
        GPU_TEVSRC texture;
        GPU_TEVOP_RGB operand;
        uint32_t constant;
    };
    static constexpr Step kSteps[5] = {{GPU_TEXTURE2, GPU_TEVOP_RGB_SRC_COLOR, 0x4A4A4A},
                                       {GPU_TEXTURE0, GPU_TEVOP_RGB_SRC_COLOR, 0x810000},
                                       {GPU_TEXTURE0, GPU_TEVOP_RGB_ONE_MINUS_SRC_COLOR, 0x001900},
                                       {GPU_TEXTURE1, GPU_TEVOP_RGB_SRC_COLOR, 0x000066},
                                       {GPU_TEXTURE1, GPU_TEVOP_RGB_ONE_MINUS_SRC_COLOR, 0x003400}};
    for (int i = 0; i < 6; i++) {
        C3D_TexEnv* env = C3D_GetTexEnv(i);
        C3D_TexEnvInit(env);
        C3D_TexEnvSrc(env, C3D_Alpha, GPU_CONSTANT, GPU_CONSTANT, GPU_CONSTANT);
        C3D_TexEnvFunc(env, C3D_Alpha, GPU_REPLACE);
        if (i == 5) {
            C3D_TexEnvSrc(env, C3D_RGB, GPU_PREVIOUS, GPU_CONSTANT, GPU_CONSTANT);
            C3D_TexEnvFunc(env, C3D_RGB, GPU_SUBTRACT);
            C3D_TexEnvScale(env, C3D_RGB, GPU_TEVSCALE_4);
            C3D_TexEnvColor(env, 0xFF452B38);
            continue;
        }
        C3D_TexEnvSrc(env, C3D_RGB, kSteps[i].texture, GPU_CONSTANT, GPU_PREVIOUS);
        C3D_TexEnvOpRgb(env, kSteps[i].operand, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_COLOR);
        C3D_TexEnvFunc(env, C3D_RGB, i == 0 ? GPU_MODULATE : GPU_MULTIPLY_ADD);
        C3D_TexEnvColor(env, 0xFF000000u | kSteps[i].constant);
    }
    C3D_TexEnvBufUpdate(C3D_Both, 0);
}

struct Average {
    uint32_t color = 0;
    bool known = false;
};

Average g_averages[8];

struct Step {
    uint32_t order = 0;
    uint32_t ksel = 0;
    uint32_t ce = 0;
    uint32_t ae = 0;
    Kind tex = Kind::One;
    bool missing = false;
    int averaged = -1;
    bool color = false;
    bool alpha = false;
    int copied = -1;
};

uint32_t swapped_color(uint32_t color, uint32_t red_green, uint32_t blue_alpha) {
    const auto channel = [&](uint32_t from) { return color >> (8 * (from & 3)) & 0xFF; };
    return channel(red_green) | channel(red_green >> 2) << 8 | channel(blue_alpha) << 16 | channel(blue_alpha >> 2) << 24;
}

bool is_constant(const Input& x) {
    return x.kind == Kind::Constant || x.kind == Kind::One || x.kind == Kind::Zero;
}

uint32_t constant_of(const Input& x) {
    return x.kind == Kind::One ? 0xFFFFFFFFu : x.kind == Kind::Constant ? x.constant : 0;
}

uint32_t mixed(uint32_t from, uint32_t to, uint32_t by) {
    uint32_t result = 0;
    for (uint32_t shift = 0; shift < 32; shift += 8) {
        const uint32_t a = from >> shift & 0xFF;
        const uint32_t b = to >> shift & 0xFF;
        const uint32_t c = by >> shift & 0xFF;
        result |= (a * (255 - c) + b * c + 127) / 255 << shift;
    }
    return result;
}

int plain_copy(uint32_t ce) {
    const uint32_t a = ce >> 12 & 15;
    const uint32_t b = ce >> 8 & 15;
    const uint32_t c = ce >> 4 & 15;
    const uint32_t d = ce & 15;
    const uint32_t from = c == 15 || a == b ? a : c == 12 ? b : 16;
    const uint32_t kept = from == 15 ? d : d == 15 ? from : 16;
    return (ce & 0x370000) == 0 && kept >= 8 && kept <= 11 ? static_cast<int>(kept) : -1;
}

void mark_used(Step* steps, uint32_t count, bool alpha) {
    bool wanted[2][4] = {{true, false, false, false}, {alpha, false, false, false}};
    bool painted = false;
    for (uint32_t i = count; i-- > 0;) {
        Step& step = steps[i];
        const uint32_t color_target = step.ce >> 22 & 3;
        const uint32_t alpha_target = step.ae >> 22 & 3;
        step.color = wanted[0][color_target];
        step.alpha = wanted[1][alpha_target];
        if (step.color) {
            step.copied = color_target != 0 || painted ? plain_copy(step.ce) : -1;
            painted = painted || color_target == 0;
        }
        wanted[0][color_target] = false;
        wanted[1][alpha_target] = false;
        for (uint32_t shift = 0; shift < 16; shift += 4) {
            const uint32_t from = step.ce >> shift & 15;
            if (step.color && from < 8) {
                wanted[from & 1][from >> 1] = true;
            }
        }
        for (uint32_t shift = 4; shift < 16; shift += 3) {
            const uint32_t from = step.ae >> shift & 7;
            if (step.alpha && from < 4) {
                wanted[1][from] = true;
            }
        }
    }
}

void translate_tev(const bool present[3]) {
    flush_pending();
    constexpr uint32_t kSlots = 6;
    constexpr uint32_t kNothing = 15;
    constexpr uint32_t kKonst = 14;
    constexpr uint32_t kPlainStage = 0x080000;
    constexpr uint32_t kKeepAlpha = 0x08FF80;
    static constexpr uint32_t kFractions[8] = {255, 223, 191, 159, 128, 96, 64, 32};
    static constexpr GPU_TESTFUNC kTests[8] = {GPU_NEVER, GPU_LESS, GPU_EQUAL, GPU_LEQUAL, GPU_GREATER, GPU_NOTEQUAL, GPU_GEQUAL, GPU_ALWAYS};
    const uint32_t* bp = bp_registers();
    const uint32_t* konst = konst_registers();
    const uint32_t stages = ((bp[0x00] >> 10) & 15) + 1;
    const SharedMaps shared = shared_maps();
    Translation translation;
    uint32_t slot = 0;
    bool absent[4] = {};
    uint32_t kvalues[4][4];
    for (uint32_t k = 0; k < 4; k++) {
        register_value(konst, k, kvalues[k]);
    }
    int writer[2][4] = {{-1, -1, -1, -1}, {-1, -1, -1, -1}};
    uint32_t updates[2] = {0, 0};
    int needs[2][32][2] = {};
    int need_count[2] = {0, 0};
    auto buffer_holds = [&](int channel, int stage, int reader) {
        if (stage > 3) {
            return false;
        }
        for (int k = stage + 1; k <= reader - 2; k++) {
            if ((updates[channel] >> k) & 1) {
                return false;
            }
        }
        for (int n = 0; n < need_count[channel]; n++) {
            int earlier = needs[channel][n][0];
            int earlier_reader = needs[channel][n][1];
            if (earlier < stage && stage <= earlier_reader - 2) {
                return false;
            }
        }
        updates[channel] |= 1u << stage;
        needs[channel][need_count[channel]][0] = stage;
        needs[channel][need_count[channel]][1] = reader;
        need_count[channel]++;
        return true;
    };
    bool channel_set = false;
    Input copies[4];
    auto reg = [&](uint32_t index, bool alpha_only) -> Input {
        int channel = alpha_only ? 1 : 0;
        int stage = writer[channel][index];
        if (!alpha_only && copies[index].kind != Kind::Zero) {
            return copies[index];
        }
        if (stage >= 0) {
            if (stage + 1 == static_cast<int>(slot) || !buffer_holds(channel, stage, static_cast<int>(slot))) {
                return kind_input(Kind::Previous, alpha_only);
            }
            return kind_input(Kind::Buffer, alpha_only);
        }
        uint32_t v[4];
        register_value(bp + 0xE0, index, v);
        return constant_input(alpha_only ? splat(v[3]) : (v[0] | (v[1] << 8) | (v[2] << 16) | (v[3] << 24)));
    };
    auto settle = [&](Step& step, bool painted) {
        const uint32_t target = (step.ce >> 22) & 3;
        const uint32_t inputs[4] = {(step.ce >> 12) & 15, (step.ce >> 8) & 15, (step.ce >> 4) & 15, step.ce & 15};
        auto lost = [&](uint32_t sel) { return (step.missing && (sel == 8 || sel == 9)) || (sel < 8 && absent[sel >> 1]); };
        const bool lost_blend = lost(inputs[0]) || lost(inputs[1]) || lost(inputs[2]);
        const bool blends = (inputs[0] != kNothing && inputs[0] != kKonst) || (inputs[1] != kNothing && inputs[1] != kKonst);
        if (!lost_blend && lost(inputs[3]) && blends) {
            step.ce |= kNothing;
        } else if (lost_blend || lost(inputs[3])) {
            uint32_t kept = inputs[0] == kNothing && inputs[3] != kNothing && !lost(inputs[3]) ? inputs[3] : kNothing;
            for (uint32_t sel : {inputs[0], inputs[1], inputs[2], inputs[3]}) {
                if (kept == kNothing && sel != kNothing && !lost(sel)) {
                    kept = sel;
                }
            }
            const bool only_offset = kept == kKonst && target != 0 && lost(inputs[3]);
            if (kept == kNothing || only_offset) {
                absent[target] = target != 0 || !painted;
                return false;
            }
            if (kept == target * 2) {
                return false;
            }
            step.ce = kPlainStage | (target << 22) | 0xFFF0 | kept;
        }
        absent[target] = false;
        return true;
    };
    Step steps[16];
    uint32_t count = 0;
    uint32_t placed = 0;
    bool hollow[4] = {};
    find_units(translation.units);
    bool painted = false;
    for (uint32_t i = 0; i < stages; i++) {
        Step step;
        step.order = bp[0x28 + i / 2] >> (12 * (i & 1));
        step.ksel = bp[0xF6 + i / 2] >> (i & 1 ? 14 : 4) & 0x3FF;
        step.ce = bp[0xC0 + 2 * i];
        step.ae = bp[0xC1 + 2 * i];
        if (step.order & 0x40) {
            int map = shared.first[step.order & 7];
            bool held = false;
            for (int u = 0; u < 3 && !held; u++) {
                if (translation.units[u] == map) {
                    if (!(placed >> u & 1)) {
                        translation.coords[u] = (step.order >> 3) & 7;
                        placed |= 1u << u;
                    }
                    if (present[u]) {
                        step.tex = u == 0 ? Kind::Texture0 : u == 1 ? Kind::Texture1 : Kind::Texture2;
                    }
                    held = true;
                }
            }
            step.averaged = !held && g_averages[map].known ? map : -1;
            step.missing = !held && step.averaged < 0;
        }
        const uint32_t base = step.ce >> 12 & 15;
        const uint32_t layer = step.ce >> 8 & 15;
        if (step.averaged >= 0 && (step.ce & 0xFF) == 0x8F && base < 8 && layer < 8 && hollow[layer >> 1] && !hollow[base >> 1]) {
            step.ce = (step.ce & 0xFF0000) | 0xFFF0 | base;
        }
        hollow[step.ce >> 22 & 3] = step.averaged >= 0 && plain_copy(step.ce) == 8;
        if (settle(step, painted)) {
            if (step.missing) {
                step.ae = kKeepAlpha;
            }
            painted = painted || (step.ce >> 22 & 3) == 0;
            steps[count++] = step;
        }
    }
    const bool alpha_used_after = alpha_matters();
    mark_used(steps, count, alpha_used_after);
    std::fill(std::begin(absent), std::end(absent), false);
    for (uint32_t i = 0; i < count && slot < kSlots; i++) {
        Step& step = steps[i];
        const Kind tex = step.tex;
        const uint32_t order = step.order;
        const uint32_t ksel = step.ksel;
        const uint32_t target = (step.ce >> 22) & 3;
        if (step.color && step.copied < 0 && target != 0 && slot + 1 >= kSlots) {
            absent[target] = true;
            continue;
        }
        const bool opaque = step.missing && writer[1][0] < 0;
        step.missing = false;
        if (step.color && !settle(step, writer[0][0] >= 0)) {
            continue;
        }
        const uint32_t ce = step.ce;
        const uint32_t ae = step.ae;
        uint32_t chan = (order >> 7) & 7;
        Kind ras = Kind::Zero;
        if (chan == 0 || chan == 1) {
            ras = Kind::Raster;
            if (!channel_set) {
                translation.channel = chan;
                channel_set = true;
            }
        }
        auto konst_value = [&](uint32_t sel, bool color) -> uint32_t {
            if (sel < 8) {
                return splat(kFractions[sel]);
            }
            if (color && sel >= 12 && sel < 16) {
                const uint32_t* k = kvalues[sel - 12];
                return k[0] | (k[1] << 8) | (k[2] << 16) | (k[3] << 24);
            }
            if (sel >= 16) {
                return splat(kvalues[(sel - 16) & 3][(sel - 16) >> 2]);
            }
            return 0;
        };
        auto swapped = [&](Kind kind, bool alpha_only, uint32_t table) -> Input {
            const uint32_t red_green = bp[0xF6 + 2 * table];
            const uint32_t blue_alpha = bp[0xF7 + 2 * table];
            const uint32_t red = red_green & 3;
            Input input = kind_input(kind, alpha_only);
            if (alpha_only) {
                const uint32_t from = blue_alpha >> 2 & 3;
                input.channel = from == 3 ? -1 : static_cast<int>(from);
            } else if ((red_green >> 2 & 3) == red && (blue_alpha & 3) == red) {
                input.channel = static_cast<int>(red);
            }
            return input;
        };
        const uint32_t ras_table = ae & 3;
        const uint32_t tex_table = ae >> 2 & 3;
        const uint32_t average = step.averaged < 0 ? 0 : swapped_color(g_averages[step.averaged].color, bp[0xF6 + 2 * tex_table], bp[0xF7 + 2 * tex_table]);
        auto color_input = [&](uint32_t sel) -> Input {
            if (sel < 8) {
                return reg(sel >> 1, (sel & 1) != 0);
            }
            if (step.averaged >= 0 && (sel == 8 || sel == 9)) {
                return constant_input(sel == 8 ? average : splat(average >> 24));
            }
            switch (sel) {
            case 8: return swapped(tex, false, tex_table);
            case 9: return swapped(tex, true, tex_table);
            case 10: return swapped(ras, false, ras_table);
            case 11: return swapped(ras, true, ras_table);
            case 12: return kind_input(Kind::One, false);
            case 13: return constant_input(0x80808080u);
            case 14: return constant_input(konst_value(ksel & 31, true));
            default: return Input{};
            }
        };
        auto alpha_input = [&](uint32_t sel) -> Input {
            if (sel < 4) {
                return reg(sel, true);
            }
            if (step.averaged >= 0 && sel == 4) {
                return constant_input(splat(average >> 24));
            }
            switch (sel) {
            case 4: return swapped(tex, true, tex_table);
            case 5: return swapped(ras, true, ras_table);
            case 6: return constant_input(konst_value((ksel >> 5) & 31, false));
            default: return Input{};
            }
        };
        if (step.color && step.copied >= 0) {
            copies[target] = color_input(static_cast<uint32_t>(step.copied));
            step.color = false;
        }
        if (!step.color && !step.alpha) {
            continue;
        }
        uint32_t color_constant = 0;
        uint32_t alpha_constant = 0;
        bool color_used = false;
        bool alpha_used = false;
        Input from = step.color ? color_input((ce >> 12) & 15) : Input{};
        Input to = step.color ? color_input((ce >> 8) & 15) : Input{};
        Input mix = step.color ? color_input((ce >> 4) & 15) : Input{};
        Input added = step.color ? color_input(ce & 15) : Input{};
        const bool plain = (ce >> 16 & 3) != 3;
        if (plain && is_constant(from) && is_constant(to) && is_constant(mix)) {
            from = constant_input(mixed(constant_of(from), constant_of(to), constant_of(mix)));
            to = mix = Input{};
        }
        auto hold = [&](const Part& part, uint32_t constant) {
            C3D_TexEnv* held = C3D_GetTexEnv(static_cast<int>(slot));
            C3D_TexEnvInit(held);
            C3D_TexEnvSrc(held, C3D_RGB, part.source[0], part.source[1], part.source[2]);
            C3D_TexEnvOpRgb(held, static_cast<GPU_TEVOP_RGB>(part.operand[0]), static_cast<GPU_TEVOP_RGB>(part.operand[1]), static_cast<GPU_TEVOP_RGB>(part.operand[2]));
            C3D_TexEnvSrc(held, C3D_Alpha, GPU_PREVIOUS, GPU_PREVIOUS, GPU_PREVIOUS);
            C3D_TexEnvFunc(held, C3D_RGB, part.func);
            C3D_TexEnvFunc(held, C3D_Alpha, GPU_REPLACE);
            C3D_TexEnvColor(held, constant);
            for (int& stage : writer[1]) {
                if (slot > 0 && stage == static_cast<int>(slot) - 1) {
                    stage = static_cast<int>(slot);
                }
            }
            slot++;
        };
        auto differ = [](const Input& x, const Input& y) { return x.kind == Kind::Constant && y.kind == Kind::Constant && ((x.constant ^ y.constant) & 0x00FFFFFFu) != 0; };
        uint32_t blend_constant = 0;
        bool blend_used = false;
        const Part blend = build_part(from, to, mix, Input{}, kPlainStage, false, blend_constant, blend_used);
        const bool crowded = blend.func == GPU_INTERPOLATE || (blend.func == GPU_MODULATE && (ce >> 18 & 1) != 0);
        if (plain && !is_zero(added) && slot + 1 < kSlots && (crowded || differ(added, from) || differ(added, to) || differ(added, mix))) {
            hold(blend, blend_constant);
            from = kind_input(Kind::Previous, false);
            to = mix = Input{};
            added = color_input(ce & 15);
        } else if (differ(from, to) && slot + 1 < kSlots && added.kind != Kind::Previous && mix.kind != Kind::Previous && mix.kind != Kind::Buffer && !is_constant(mix)) {
            uint32_t constant = 0;
            bool used = false;
            const Part first = build_part(Input{}, Input{}, Input{}, from, kPlainStage, false, constant, used);
            hold(first, constant);
            from = kind_input(Kind::Previous, false);
        }
        const Part color = step.color ? build_part(from, to, mix, added, ce, false, color_constant, color_used) : Part{};
        const Part alpha = step.alpha ? build_part(alpha_input((ae >> 13) & 7), alpha_input((ae >> 10) & 7), alpha_input((ae >> 7) & 7),
                                                   opaque ? kind_input(Kind::One, true) : alpha_input((ae >> 4) & 7), ae, true, alpha_constant, alpha_used)
                                      : Part{};
        C3D_TexEnv* env = C3D_GetTexEnv(static_cast<int>(slot));
        C3D_TexEnvInit(env);
        C3D_TexEnvSrc(env, C3D_RGB, color.source[0], color.source[1], color.source[2]);
        C3D_TexEnvSrc(env, C3D_Alpha, alpha.source[0], alpha.source[1], alpha.source[2]);
        C3D_TexEnvOpRgb(env, static_cast<GPU_TEVOP_RGB>(color.operand[0]), static_cast<GPU_TEVOP_RGB>(color.operand[1]),
                        static_cast<GPU_TEVOP_RGB>(color.operand[2]));
        C3D_TexEnvOpAlpha(env, static_cast<GPU_TEVOP_A>(alpha.operand[0]), static_cast<GPU_TEVOP_A>(alpha.operand[1]), static_cast<GPU_TEVOP_A>(alpha.operand[2]));
        C3D_TexEnvFunc(env, C3D_RGB, color.func);
        C3D_TexEnvFunc(env, C3D_Alpha, alpha.func);
        C3D_TexEnvScale(env, C3D_RGB, color.scale);
        C3D_TexEnvScale(env, C3D_Alpha, alpha.scale);
        C3D_TexEnvColor(env, (color_constant & 0x00FFFFFFu) | (alpha_constant & 0xFF000000u));
        const bool written[2] = {step.color, step.alpha};
        const uint32_t targets[2] = {target, ae >> 22 & 3};
        for (int k = 0; k < 2; k++) {
            for (int& stage : writer[k]) {
                if (!written[k] && slot > 0 && stage == static_cast<int>(slot) - 1) {
                    stage = static_cast<int>(slot);
                }
            }
            if (written[k]) {
                writer[k][targets[k]] = static_cast<int>(slot);
            }
        }
        if (step.color) {
            copies[target] = Input{};
        }
        slot++;
    }
    const int last = static_cast<int>(slot) - 1;
    if (slot > 0 && slot < kSlots && (writer[0][0] != last || (alpha_used_after && writer[1][0] != last))) {
        uint32_t constants[2] = {};
        bool used[2] = {};
        C3D_TexEnv* env = C3D_GetTexEnv(static_cast<int>(slot));
        C3D_TexEnvInit(env);
        const Part color = build_part(Input{}, Input{}, Input{}, reg(0, false), kPlainStage, false, constants[0], used[0]);
        const Part alpha = build_part(Input{}, Input{}, Input{}, reg(0, true), kPlainStage, true, constants[1], used[1]);
        C3D_TexEnvSrc(env, C3D_RGB, color.source[0], color.source[1], color.source[2]);
        C3D_TexEnvSrc(env, C3D_Alpha, alpha.source[0], alpha.source[1], alpha.source[2]);
        C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
        C3D_TexEnvColor(env, (constants[0] & 0x00FFFFFFu) | (constants[1] & 0xFF000000u));
        slot++;
    }
    translation.stages = slot;
    for (uint32_t i = slot; i < kSlots; i++) {
        C3D_TexEnvInit(C3D_GetTexEnv(static_cast<int>(i)));
    }
    C3D_TexEnvBufUpdate(C3D_RGB, static_cast<int>(updates[0]));
    C3D_TexEnvBufUpdate(C3D_Alpha, static_cast<int>(updates[1]));
    if (stages >= 6 && bp[0xC0] == 0x00F8E2 && bp[0xC2] == 0x10F8E0 && translation.units[2] >= 0 && present[0] && present[1] && present[2]) {
        video_combiners();
    }
    uint32_t test = bp[0xF3];
    uint32_t first = (test >> 16) & 7;
    uint32_t second = (test >> 19) & 7;
    uint32_t logic = (test >> 22) & 3;
    if (logic == 0 && first != 7) {
        C3D_AlphaTest(true, kTests[first], static_cast<int>(test & 255));
    } else if (logic == 0 && second != 7) {
        C3D_AlphaTest(true, kTests[second], static_cast<int>((test >> 8) & 255));
    } else {
        C3D_AlphaTest(false, GPU_ALWAYS, 0);
    }
    g_translation = translation;
}

uint64_t tev_key(const bool present[3], const uint32_t intensity[3]) {
    const uint32_t* bp = bp_registers();
    const uint32_t* konst = konst_registers();
    uint64_t hash = 1469598103934665603ull;
    auto mix = [&](uint32_t value) { hash = (hash ^ value) * 1099511628211ull; };
    mix((bp[0x00] & 0x3C00) | alpha_matters());
    const uint32_t stages = ((bp[0x00] >> 10) & 15) + 1;
    for (uint32_t i = 0x28; i < 0x28 + (stages + 1) / 2; i++) {
        mix(bp[i]);
    }
    for (uint32_t i = 0xC0; i < 0xC0 + 2 * stages; i++) {
        mix(bp[i]);
    }
    for (uint32_t i = 0xE0; i < 0xE8; i++) {
        mix(bp[i]);
    }
    for (uint32_t i = 0xF3; i < 0xF6 + (stages + 1) / 2; i++) {
        mix(bp[i]);
    }
    for (uint32_t i = 0xF6 + (stages + 1) / 2; i < 0xFE; i++) {
        mix(bp[i] & 15);
    }
    for (uint32_t i = 0; i < 8; i++) {
        mix(konst[i]);
    }
    const SharedMaps shared = shared_maps();
    for (uint8_t map : shared.first) {
        mix(map);
    }
    for (const Average& average : g_averages) {
        mix(average.known ? average.color : 0);
        mix(average.known);
    }
    mix(static_cast<uint32_t>(present[0]) | (static_cast<uint32_t>(present[1]) << 1) | (static_cast<uint32_t>(present[2]) << 2) | (intensity[0] << 3) | (intensity[1] << 5) | (intensity[2] << 7));
    return hash;
}

void flush_vertices() {
    if (g_used > g_flushed) {
        GSPGPU_FlushDataCache(g_vertices + g_flushed, sizeof(Vertex) * (g_used - g_flushed));
        g_flushed = g_used;
    }
    if (g_raw_used > g_raw_flushed) {
        GSPGPU_FlushDataCache(g_raw + g_raw_flushed, sizeof(RawVertex) * (g_raw_used - g_raw_flushed));
        g_raw_flushed = g_raw_used;
    }
    if (g_index_used > g_index_flushed) {
        GSPGPU_FlushDataCache(g_raw_indices + g_index_flushed, sizeof(uint16_t) * (g_index_used - g_index_flushed));
        g_index_flushed = g_index_used;
    }
}

void use_view() {
    const ViewShape& view = kViews[g_view];
    C3D_FrameDrawOn(view.bottom ? g_bottom : g_target);
    if (view.first_row > 0 || view.last_row < 240) {
        C3D_SetScissor(GPU_SCISSOR_NORMAL, static_cast<u32>(240 - view.last_row), 0, static_cast<u32>(240 - view.first_row), view.bottom ? 320 : 400);
    } else {
        C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
    }
}

void restart_frame() {
    flush_pending();
    flush_vertices();
    C3D_RenderTargetSetOutput(nullptr, GFX_TOP, GFX_LEFT, 0);
    C3D_RenderTargetSetOutput(nullptr, GFX_BOTTOM, GFX_LEFT, 0);
    C3D_FrameEnd(0);
    C3D_RenderTargetSetOutput(g_target, GFX_TOP, GFX_LEFT, kDisplayTransfer);
    C3D_RenderTargetSetOutput(g_bottom, GFX_BOTTOM, GFX_LEFT, kDisplayTransfer);
    C3D_FrameBegin(0);
    use_view();
    g_used = 0;
    g_flushed = 0;
    reset_raw();
    g_bound[0] = g_bound[1] = g_bound[2] = nullptr;
    g_env_key = ~0ull;
    g_queued = 0;
}

constexpr size_t kAllocatorReserve = 16384;

bool init_texture(C3D_Tex* texture, uint32_t width, uint32_t height, GPU_TEXCOLOR format, bool video, uint32_t smaller = 0) {
    const size_t bits = format == GPU_RGBA8 ? 32 : format == GPU_L8 || format == GPU_LA4 ? 8 : 16;
    const size_t bytes = static_cast<size_t>(width) * height * bits / 8 * (smaller ? 4 : 3) / 3 + kAllocatorReserve;
    C3D_TexInitParams params = {static_cast<u16>(width), static_cast<u16>(height), static_cast<u8>(smaller), format, GPU_TEX_2D, true};
    if (video && vramSpaceFree() > bytes && C3D_TexInitWithParams(texture, nullptr, params)) {
        return true;
    }
    params.onVram = false;
    return linearSpaceFree() > bytes && C3D_TexInitWithParams(texture, nullptr, params);
}

uint8_t* take_staging(size_t bytes) {
    bytes = (bytes + 127) & ~static_cast<size_t>(127);
    if (g_staging_used + bytes > kStagingBytes) {
        restart_frame();
        g_staging_used = 0;
    }
    uint8_t* staging = g_staging + g_staging_used;
    g_staging_used += bytes;
    return staging;
}

void make_room() {
    if (g_in_frame && (gpuCmdBufSize - gpuCmdBufOffset < 16384 || g_queued >= 12)) {
        restart_frame();
    }
}

void drop_textures() {
    g_bound[0] = g_bound[1] = g_bound[2] = nullptr;
    for (auto& [key, texture] : g_textures) {
        C3D_TexDelete(&texture.tex);
    }
    g_textures.clear();
}

uint32_t fitted_side(uint32_t side, uint32_t limit) {
    uint32_t fitted = 8;
    while (fitted < side && fitted < limit) {
        fitted <<= 1;
    }
    return fitted;
}

uint32_t morton(uint32_t x, uint32_t y) {
    return (x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) | ((x & 4) << 2) | ((y & 4) << 3);
}

CopyTexture g_movie[3] = {};
uint32_t g_movie_sequence = 0;

uint32_t power_of_two(uint32_t value) {
    uint32_t side = 8;
    while (side < value) {
        side <<= 1;
    }
    return side;
}

void write_movie_plane(CopyTexture& copy, const uint8_t* source, unsigned width, unsigned height, unsigned stride) {
    uint32_t across = power_of_two(height);
    uint32_t down = power_of_two(width);
    if (!copy.tex.data || copy.tex.width != across || copy.tex.height != down) {
        if (copy.tex.data) {
            unbind(&copy.tex);
            C3D_TexDelete(&copy.tex);
        }
        if (!init_texture(&copy.tex, across, down, GPU_L8, false)) {
            copy.tex.data = nullptr;
            return;
        }
        C3D_TexSetFilter(&copy.tex, GPU_LINEAR, GPU_LINEAR);
        C3D_TexSetWrap(&copy.tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
        std::memset(copy.tex.data, 0, copy.tex.size);
    }
    uint8_t* out = static_cast<uint8_t*>(copy.tex.data);
    uint32_t tiles_per_row = across / 8;
    for (uint32_t x = 0; x < std::min<uint32_t>(width + 1, down); x++) {
        uint32_t row = down - 1 - x;
        uint32_t from_x = std::min<uint32_t>(x, width - 1);
        for (uint32_t y = 0; y < std::min<uint32_t>(height + 1, across); y++) {
            out[((row / 8) * tiles_per_row + y / 8) * 64 + morton(y & 7, row & 7)] = source[std::min<uint32_t>(y, height - 1) * stride + from_x];
        }
    }
    GSPGPU_FlushDataCache(copy.tex.data, copy.tex.size);
    copy.u0 = 0.0f;
    copy.u1 = static_cast<float>(height) / across;
    copy.v0 = 0.0f;
    copy.v1 = static_cast<float>(width) / down;
    unbind(&copy.tex);
}

bool newest_movie() {
    if (!native_movie::active()) {
        return false;
    }
    native_movie::newest(g_movie_sequence, [](const native_movie::Planes& planes) {
        static constexpr int kPlaneForUnit[3] = {1, 2, 0};
        for (int u = 0; u < 3; u++) {
            int p = kPlaneForUnit[u];
            write_movie_plane(g_movie[u], planes.data[p], planes.width[p], planes.height[p], planes.stride[p]);
        }
    });
    return g_movie[0].tex.data && g_movie[1].tex.data && g_movie[2].tex.data;
}

bool movie_textures() {
    const uint32_t* bp = bp_registers();
    return bp[0xC0] == 0x00F8E2 && bp[0xC2] == 0x10F8E0 && newest_movie();
}

GPU_TEXTURE_WRAP_PARAM wrap(uint32_t mode) {
    return mode == 1 ? GPU_REPEAT : mode == 2 ? GPU_MIRRORED_REPEAT : GPU_CLAMP_TO_EDGE;
}

constexpr uint32_t kSmallerLevels = 2;
constexpr uint32_t kFontSheetWidth = 128;
constexpr uint32_t kFontSheetHeight = 256;

std::vector<uint32_t> halved(const std::vector<uint32_t>& from, uint32_t width, uint32_t height) {
    constexpr uint32_t kPairs = 0x00FF00FF;
    std::vector<uint32_t> to(static_cast<size_t>(width) * height);
    size_t i = 0;
    for (uint32_t y = 0; y < height; y++) {
        const uint32_t* above = from.data() + static_cast<size_t>(y) * 4 * width;
        const uint32_t* below = above + static_cast<size_t>(width) * 2;
        for (uint32_t x = 0; x < width; x++, i++) {
            const uint32_t c[4] = {above[x * 2], above[x * 2 + 1], below[x * 2], below[x * 2 + 1]};
            const uint32_t alpha = (c[0] >> 24) + (c[1] >> 24) + (c[2] >> 24) + (c[3] >> 24);
            if (alpha == 0) {
                continue;
            }
            if (alpha == 4 * 255) {
                const uint32_t red_blue = (c[0] & kPairs) + (c[1] & kPairs) + (c[2] & kPairs) + (c[3] & kPairs);
                const uint32_t green = (c[0] & 0xFF00) + (c[1] & 0xFF00) + (c[2] & 0xFF00) + (c[3] & 0xFF00);
                to[i] = (red_blue >> 2 & kPairs) | (green >> 2 & 0xFF00) | 0xFF000000u;
                continue;
            }
            uint32_t sum[3] = {};
            for (uint32_t texel : c) {
                for (uint32_t k = 0; k < 3; k++) {
                    sum[k] += (texel >> (8 * k) & 0xFF) * (texel >> 24);
                }
            }
            to[i] = sum[0] / alpha | sum[1] / alpha << 8 | sum[2] / alpha << 16 | alpha / 4 << 24;
        }
    }
    return to;
}

void average_row(const uint32_t* from, uint32_t stride, uint32_t from_width, uint32_t* to, uint32_t width, uint32_t down) {
    constexpr uint32_t kPairs = 0x00FF00FF;
    const uint32_t across = std::max<uint32_t>(1, from_width >> __builtin_ctz(width));
    const uint32_t count = across * down;
    const uint32_t width_bits = static_cast<uint32_t>(__builtin_ctz(width));
    if (count == 1 && from_width == width) {
        std::memcpy(to, from, width * sizeof *to);
        return;
    }
    for (uint32_t x = 0; x < width; x++) {
        const uint32_t* corner = from + (x * from_width >> width_bits);
        uint32_t red_blue = 0;
        uint32_t green_alpha = 0;
        for (uint32_t v = 0; v < down; v++) {
            for (uint32_t u = 0; u < across; u++) {
                const uint32_t c = corner[v * stride + u];
                red_blue += c & kPairs;
                green_alpha += c >> 8 & kPairs;
            }
        }
        if ((count & (count - 1)) == 0) {
            const uint32_t bits = static_cast<uint32_t>(__builtin_ctz(count));
            to[x] = (red_blue >> bits & kPairs) | (green_alpha >> bits & kPairs) << 8;
        } else {
            to[x] = (red_blue & 0xFFFF) / count | (green_alpha & 0xFFFF) / count << 8 | (red_blue >> 16) / count << 16 | (green_alpha >> 16) / count << 24;
        }
    }
}

template <typename Texel, typename Pack>
void store_texels(uint8_t* staging, uint32_t width, uint32_t flipped, const uint32_t* row, Pack pack) {
    static constexpr uint8_t kAcross[8] = {0, 1, 4, 5, 16, 17, 20, 21};
    Texel* tiles = reinterpret_cast<Texel*>(staging) + (flipped / 8) * width * 8 + morton(0, flipped & 7);
    for (uint32_t x = 0; x < width; x += 8, tiles += 64) {
        for (uint32_t i = 0; i < 8; i++) {
            tiles[kAcross[i]] = static_cast<Texel>(pack(row[x + i]));
        }
    }
}

void store_row(uint8_t* staging, uint32_t width, uint32_t flipped, const uint32_t* row, GPU_TEXCOLOR format) {
    if (format == GPU_LA4) {
        store_texels<uint8_t>(staging, width, flipped, row, [](uint32_t c) { return (c & 0xF0) | c >> 28; });
    } else if (format == GPU_RGB565) {
        store_texels<uint16_t>(staging, width, flipped, row, [](uint32_t c) { return (c & 0xF8) << 8 | (c >> 5 & 0x07E0) | (c >> 19 & 0x1F); });
    } else if (format == GPU_RGBA5551) {
        store_texels<uint16_t>(staging, width, flipped, row, [](uint32_t c) { return (c & 0xF8) << 8 | (c >> 5 & 0x07C0) | (c >> 18 & 0x3E) | c >> 31; });
    } else {
        store_texels<uint16_t>(staging, width, flipped, row, [](uint32_t c) { return (c & 0xF0) << 8 | (c >> 4 & 0x0F00) | (c >> 16 & 0xF0) | c >> 28; });
    }
}

uint64_t content_key(const TextureRequest& request) {
    uint64_t key = request.key;
    const size_t words = request.size / 4;
    const uint32_t* data = reinterpret_cast<const uint32_t*>(request.source);
    for (size_t i = 0; i < 16 && words > 0; i++) {
        key = (key ^ data[i * words / 16]) * 1099511628211ull;
    }
    if (request.tlut) {
        const uint32_t* palette = reinterpret_cast<const uint32_t*>(request.tlut);
        for (uint32_t i = 0; i < 4; i++) {
            key = (key ^ palette[i]) * 1099511628211ull;
        }
    }
    return key;
}

Average average_for(uint32_t map) {
    constexpr size_t kMaxAverages = 4096;
    constexpr uint32_t kSmallestSide = 8;
    static std::unordered_map<uint64_t, uint32_t> known;
    const TextureRequest request = describe_texture(map);
    if (!request.valid || !request.supported || g_copy_targets.count(request.address & kAddressMask) != 0) {
        return {};
    }
    const uint64_t key = content_key(request);
    const auto found = known.find(key);
    if (found != known.end()) {
        return {found->second, true};
    }
    uint32_t level = 0;
    while (level + 1 < request.levels && std::min(request.width, request.height) >> (level + 1) >= kSmallestSide) {
        level++;
    }
    const std::vector<uint32_t> pixels =
        decode_texture(request.source + request.offsets[level], request.width >> level, request.height >> level, request.format, request.tlut, request.tlut_format);
    if (pixels.empty()) {
        return {};
    }
    uint64_t sums[4] = {};
    for (const uint32_t pixel : pixels) {
        for (uint32_t c = 0; c < 4; c++) {
            sums[c] += pixel >> (8 * c) & 0xFF;
        }
    }
    uint32_t color = 0;
    for (uint32_t c = 0; c < 4; c++) {
        color |= static_cast<uint32_t>((sums[c] + pixels.size() / 2) / pixels.size()) << (8 * c);
    }
    if (known.size() >= kMaxAverages) {
        known.clear();
    }
    known.emplace(key, color);
    return {color, true};
}

void find_averages(const int units[3]) {
    const uint32_t* bp = bp_registers();
    const uint32_t stages = ((bp[0x00] >> 10) & 15) + 1;
    const SharedMaps shared = shared_maps();
    std::fill(std::begin(g_averages), std::end(g_averages), Average{});
    for (uint32_t i = 0; units[2] >= 0 && i < stages; i++) {
        const uint32_t order = bp[0x28 + i / 2] >> (12 * (i & 1));
        const int map = shared.first[order & 7];
        if ((order & 0x40) && map != units[0] && map != units[1] && map != units[2] && !g_averages[map].known) {
            g_averages[map] = average_for(static_cast<uint32_t>(map));
        }
    }
}

C3D_Tex* texture_for(uint32_t map, bool& copied, const CopyTexture*& copy) {
    TextureRequest request = describe_texture(map);
    copy = nullptr;
    copied = g_copy_targets.count(request.address & kAddressMask) != 0;
    if (copied) {
        auto found = g_copy_textures.find(request.address & kAddressMask);
        if (found != g_copy_textures.end()) {
            found->second.used = g_frame;
            copy = &found->second;
            copied = false;
            return &found->second.tex;
        }
        return nullptr;
    }
    if (!request.valid || !request.supported) {
        return nullptr;
    }
    SamplerParams params = sampler_params(map, false);
    uint64_t key = content_key(request) ^ (static_cast<uint64_t>(params.wrap_s | (params.wrap_t << 2)) << 60);
    const bool shrunk = kViews[g_view].bottom || (request.format == 0 && request.width == kFontSheetWidth && request.height == kFontSheetHeight);
    if (shrunk) {
        key = (key ^ 1) * 1099511628211ull;
    }
    auto found = g_textures.find(key);
    if (found != g_textures.end()) {
        found->second.used = g_frame;
        return &found->second.tex;
    }
    if (g_flush_textures || g_uploads >= kMaxUploadsPerFrame) {
        copied = true;
        return nullptr;
    }
    g_uploads++;
    bool gray = request.format <= 3;
    GPU_TEXCOLOR color_format = gray ? GPU_LA4 : request.format == 4 ? GPU_RGB565 : request.format == 14 ? GPU_RGBA5551 : GPU_RGBA4;
    uint32_t limit = gray || shrunk ? kMaxGrayTextureSide : kMaxTextureSide;
    uint32_t width = fitted_side(request.width, limit);
    uint32_t height = fitted_side(request.height, limit);
    uint32_t level = 0;
    while (level + 1 < request.levels && request.width >> (level + 1) >= width && request.height >> (level + 1) >= height) {
        level++;
    }
    const uint32_t from_width = request.width >> level;
    const uint32_t from_height = request.height >> level;
    const std::vector<uint32_t> pixels = decode_texture(request.source + request.offsets[level], from_width, from_height, request.format, request.tlut, request.tlut_format);
    if (pixels.size() < static_cast<size_t>(from_width) * from_height) {
        return nullptr;
    }
    uint32_t smaller = 0;
    while (shrunk && smaller < kSmallerLevels && std::min(width, height) >> (smaller + 1) >= 8) {
        smaller++;
    }
    std::vector<uint32_t> reduced(smaller ? static_cast<size_t>(width) * height : 0);
    Texture texture;
    texture.used = g_frame;
    auto allocate = [&] {
        return init_texture(&texture.tex, width, height, color_format, true, smaller);
    };
    if (!allocate()) {
        make_room();
        flush_pending();
        flush_vertices();
        C3D_FrameSplit(0);
        g_queued += 1;
        for (auto it = g_textures.begin(); it != g_textures.end();) {
            if (it->second.used + 1 < g_frame) {
                unbind(&it->second.tex);
                C3D_TexDelete(&it->second.tex);
                it = g_textures.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = g_copy_textures.begin(); it != g_copy_textures.end();) {
            if (it->second.used + kCopyIdleFrames < g_frame) {
                unbind(&it->second.tex);
                C3D_TexDelete(&it->second.tex);
                it = g_copy_textures.erase(it);
            } else {
                ++it;
            }
        }
        if (!allocate()) {
            g_flush_textures = true;
            return nullptr;
        }
    }
    uint8_t* staging = take_staging(static_cast<size_t>(width) * height * (gray ? 1 : 2));
    std::vector<uint32_t> row(width);
    const uint32_t down = std::max<uint32_t>(1, from_height / height);
    for (uint32_t y = 0; y < height; y++) {
        average_row(pixels.data() + static_cast<size_t>(y * from_height / height) * from_width, from_width, from_width, row.data(), width, down);
        store_row(staging, width, height - 1 - y, row.data(), color_format);
        if (smaller) {
            std::copy(row.begin(), row.end(), reduced.begin() + static_cast<ptrdiff_t>(y) * width);
        }
    }
    GSPGPU_FlushDataCache(staging, width * height * (gray ? 1 : 2));
    make_room();
    flush_pending();
    flush_vertices();
    C3D_TexLoadImage(&texture.tex, staging, GPU_TEXFACE_2D, 0);
    g_queued += 2;
    for (uint32_t step = 1; step <= smaller; step++) {
        const uint32_t w = width >> step;
        const uint32_t h = height >> step;
        reduced = halved(reduced, w, h);
        staging = take_staging(static_cast<size_t>(w) * h * (gray ? 1 : 2));
        for (uint32_t y = 0; y < h; y++) {
            const auto from = reduced.begin() + static_cast<ptrdiff_t>(y) * w;
            std::copy(from, from + w, row.begin());
            if (request.format == 0) {
                for (uint32_t x = 0; x < w; x++) {
                    const uint32_t ink = std::min<uint32_t>(255, (row[x] & 0xFF) * 3 / 2);
                    const uint32_t cover = std::min<uint32_t>(255, (row[x] >> 24) * 3 / 2);
                    row[x] = ink | (row[x] & 0x00FFFF00) | cover << 24;
                }
            }
            store_row(staging, w, h - 1 - y, row.data(), color_format);
        }
        GSPGPU_FlushDataCache(staging, w * h * (gray ? 1 : 2));
        make_room();
        C3D_TexLoadImage(&texture.tex, staging, GPU_TEXFACE_2D, static_cast<int>(step));
        g_queued += 1;
    }
    C3D_TexSetFilter(&texture.tex, GPU_LINEAR, smaller ? GPU_LINEAR : GPU_NEAREST);
    C3D_TexSetFilterMipmap(&texture.tex, GPU_LINEAR);
    C3D_TexSetLodBias(&texture.tex, -0.5f);
    C3D_TexSetWrap(&texture.tex, wrap(params.wrap_s), wrap(params.wrap_t));
    return &g_textures.emplace(key, texture).first->second.tex;
}

bool ready() {
    if (g_ready || g_failed) {
        return g_ready;
    }
    gfxInitDefault();
    if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * 2)) {
        log::write("video", "citro3d could not start");
        g_failed = true;
        return false;
    }
    g_target = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
    g_bottom = C3D_RenderTargetCreate(240, 320, GPU_RB_RGBA8, GPU_RB_DEPTH16);
    g_vertices = static_cast<Vertex*>(linearAlloc(sizeof(Vertex) * kMaxVertices));
    g_staging = static_cast<uint8_t*>(linearAlloc(kStagingBytes));
    g_raw = static_cast<RawVertex*>(linearAlloc(sizeof(RawVertex) * kMaxRawVertices));
    g_raw_indices = static_cast<uint16_t*>(linearAlloc(sizeof(uint16_t) * kMaxRawIndices));
    if (!g_target || !g_bottom || !g_vertices || !g_staging || !g_raw || !g_raw_indices) {
        log::write("video", "no linear memory for the 3DS renderer");
        g_failed = true;
        return false;
    }
    C3D_RenderTargetSetOutput(g_target, GFX_TOP, GFX_LEFT, kDisplayTransfer);
    C3D_RenderTargetSetOutput(g_bottom, GFX_BOTTOM, GFX_LEFT, kDisplayTransfer);
    g_shader_binary = DVLB_ParseFile(const_cast<u32*>(reinterpret_cast<const u32*>(wp_3ds_shader_shbin)), wp_3ds_shader_shbin_size);
    shaderProgramInit(&g_program);
    shaderProgramSetVsh(&g_program, &g_shader_binary->DVLE[0]);
    C3D_BindProgram(&g_program);
    C3D_AttrInfo* attributes = C3D_GetAttrInfo();
    AttrInfo_Init(attributes);
    AttrInfo_AddLoader(attributes, 0, GPU_FLOAT, 4);
    AttrInfo_AddLoader(attributes, 1, GPU_FLOAT, 4);
    AttrInfo_AddLoader(attributes, 2, GPU_FLOAT, 2);
    AttrInfo_AddLoader(attributes, 3, GPU_FLOAT, 2);
    AttrInfo_AddLoader(attributes, 4, GPU_FLOAT, 2);
    C3D_BufInfo* buffers = C3D_GetBufInfo();
    BufInfo_Init(buffers);
    BufInfo_Add(buffers, g_vertices, sizeof(Vertex), 5, 0x43210);
    g_attributes = *attributes;
    g_buffers = *buffers;
    g_raw_binary = DVLB_ParseFile(const_cast<u32*>(reinterpret_cast<const u32*>(wp_3ds_raw_shader_shbin)), wp_3ds_raw_shader_shbin_size);
    shaderProgramInit(&g_raw_program);
    shaderProgramSetVsh(&g_raw_program, &g_raw_binary->DVLE[0]);
    g_uniform_location = shaderInstanceGetUniformLocation(g_raw_program.vertexShader, "rows");
    g_units_location = shaderInstanceGetUniformLocation(g_raw_program.vertexShader, "units");
    g_model_binary = DVLB_ParseFile(const_cast<u32*>(reinterpret_cast<const u32*>(wp_3ds_model_shader_shbin)), wp_3ds_model_shader_shbin_size);
    shaderProgramInit(&g_model_program);
    shaderProgramSetVsh(&g_model_program, &g_model_binary->DVLE[0]);
    auto location = [](const char* name) { return static_cast<int>(shaderInstanceGetUniformLocation(g_model_program.vertexShader, name)); };
    g_model_rows = location("rows");
    g_model_units = location("units");
    g_model_bones = location("bones");
    g_model_lights = location("lights");
    g_model_ambient = location("ambient");
    g_model_pick = location("pick");
    g_model_posed = location("posed");
    g_model_lit = location("lit");
    AttrInfo_Init(&g_raw_attributes);
    AttrInfo_AddLoader(&g_raw_attributes, 0, GPU_FLOAT, 3);
    AttrInfo_AddLoader(&g_raw_attributes, 1, GPU_UNSIGNED_BYTE, 4);
    AttrInfo_AddLoader(&g_raw_attributes, 2, GPU_FLOAT, 2);
    AttrInfo_AddLoader(&g_raw_attributes, 3, GPU_FLOAT, 2);
    AttrInfo_AddLoader(&g_raw_attributes, 4, GPU_FLOAT, 2);
    BufInfo_Init(&g_raw_buffers);
    BufInfo_Add(&g_raw_buffers, g_raw, sizeof(RawVertex), 5, 0x43210);
    C3D_CullFace(GPU_CULL_NONE);
    make_pictures();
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

uint32_t g_blend_word = ~0u;
uint32_t g_state_word = ~0u;

constexpr float kFarthest = 10240.0f;
constexpr float kFlatDepth = 1.0f / 8192.0f;
constexpr uint32_t kFogSteps = 128;
constexpr size_t kFogTables = 8;

struct FogTable {
    uint32_t words[7] = {};
    uint32_t used = 0;
    C3D_FogLut lut;
};

FogTable g_fog_tables[kFogTables];
uint32_t g_fog_uses = 0;
uint32_t g_depth_key = 0;
bool g_depth_known = false;

float register_float(uint32_t bits) {
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

uint32_t depth_key() {
    const uint32_t* bp = bp_registers();
    const uint32_t* xf = xf_registers();
    uint32_t hash = 2166136261u;
    for (uint32_t word : {bp[0xEE], bp[0xEF], bp[0xF0], bp[0xF1], bp[0xF2], xf[0x1024], xf[0x1025], xf[0x1026] | (bp[0x40] & 0xE) << 8}) {
        hash = (hash ^ word) * 16777619u;
        hash ^= hash >> 15;
    }
    return hash;
}

float fog_amount(const uint32_t* bp, float depth) {
    const auto short_float = [](uint32_t value) { return register_float((value >> 19 & 1) << 31 | (value >> 11 & 0xFF) << 23 | (value & 0x7FF) << 12); };
    const int32_t z = static_cast<int32_t>(std::clamp(depth, 0.0f, 16777215.0f));
    const int32_t gap = static_cast<int32_t>(bp[0xEF] & 0xFFFFFF) - (z >> (bp[0xF0] & 31));
    const float amount = gap == 0 ? 1.0f : std::clamp(short_float(bp[0xEE]) * 16777216.0f / static_cast<float>(gap) - short_float(bp[0xF1]), 0.0f, 1.0f);
    const float left = 1.0f - amount;
    switch (bp[0xF1] >> 21 & 7) {
    case 4:
        return 1.0f - std::exp2(-8.0f * amount);
    case 5:
        return 1.0f - std::exp2(-8.0f * amount * amount);
    case 6:
        return std::exp2(-8.0f * left);
    case 7:
        return std::exp2(-8.0f * left * left);
    default:
        return amount;
    }
}

C3D_FogLut* fog_table() {
    const uint32_t* bp = bp_registers();
    const uint32_t* xf = xf_registers();
    const uint32_t words[7] = {bp[0xEE], bp[0xEF], bp[0xF0], bp[0xF1], xf[0x1024], xf[0x1025], xf[0x101C] ^ xf[0x101F] << 1};
    FogTable* oldest = g_fog_tables;
    for (FogTable& table : g_fog_tables) {
        if (table.used != 0 && std::memcmp(table.words, words, sizeof words) == 0) {
            table.used = ++g_fog_uses;
            return &table.lut;
        }
        if (table.used < oldest->used) {
            oldest = &table;
        }
    }
    float clear[2 * kFogSteps];
    float before = 1.0f;
    for (uint32_t i = 0; i <= kFogSteps; i++) {
        const float eye = std::max(static_cast<float>(i) * kFarthest / kFogSteps, 0.01f);
        const float depth = (register_float(xf[0x1025]) / eye - register_float(xf[0x1024])) * register_float(xf[0x101C]) + register_float(xf[0x101F]);
        const float now = 1.0f - fog_amount(bp, depth);
        if (i > 0) {
            clear[i - 1] = before;
            clear[kFogSteps + i - 1] = now - before;
        }
        before = now;
    }
    FogLut_FromArray(&oldest->lut, clear);
    std::memcpy(oldest->words, words, sizeof words);
    oldest->used = ++g_fog_uses;
    return &oldest->lut;
}

void apply_depth() {
    const uint32_t key = depth_key();
    if (g_depth_known && key == g_depth_key) {
        return;
    }
    g_depth_key = key;
    g_depth_known = true;
    const uint32_t* bp = bp_registers();
    const bool flat = xf_registers()[0x1026] != 0;
    if (flat) {
        const float scale = (bp[0x40] & 0xE) == 0xE ? 1.0f : kFlatDepth;
        C3D_DepthMap(false, scale, scale);
    } else {
        C3D_DepthMap(false, 0.0f, 1.0f / kFarthest);
    }
    if (flat || (bp[0xF1] >> 21 & 7) == 0) {
        C3D_FogGasMode(GPU_NO_FOG, GPU_PLAIN_DENSITY, false);
        return;
    }
    const uint32_t color = bp[0xF2];
    C3D_FogGasMode(GPU_FOG, GPU_PLAIN_DENSITY, false);
    C3D_FogColor((color >> 16 & 0xFF) | (color & 0xFF00) | (color & 0xFF) << 16);
    C3D_FogLutBind(fog_table());
}

void plain_depth() {
    g_depth_known = false;
    C3D_DepthMap(true, -1.0f, 0.0f);
    C3D_FogGasMode(GPU_NO_FOG, GPU_PLAIN_DENSITY, false);
    C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
}

void apply_state() {
    apply_depth();
    if (g_shading) {
        C3D_DepthTest(true, GPU_LEQUAL, GPU_WRITE_COLOR);
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_ZERO, GPU_ONE);
        g_state_word = ~0u;
        g_blend_word = ~0u;
        return;
    }
    static constexpr GPU_TESTFUNC kTests[8] = {GPU_NEVER, GPU_LESS, GPU_EQUAL, GPU_LEQUAL, GPU_GREATER, GPU_NOTEQUAL, GPU_GEQUAL, GPU_ALWAYS};
    uint32_t& blend_word = g_blend_word;
    const uint32_t* bp = bp_registers();
    uint32_t depth = bp[0x40] & 0x1F;
    const bool has_alpha = (bp[0x43] & 7) == 1;
    uint32_t blend_mode = (bp[0x41] & (has_alpha ? 0xFFFF : 0xFFEF)) | (static_cast<uint32_t>(has_alpha) << 16);
    uint32_t mask = ((blend_mode & 8) ? (GPU_WRITE_RED | GPU_WRITE_GREEN | GPU_WRITE_BLUE) : 0) | ((blend_mode & 16) ? GPU_WRITE_ALPHA : 0) | ((depth & 0x11) == 0x11 ? GPU_WRITE_DEPTH : 0);
    uint32_t& state_word = g_state_word;
    if ((depth | (mask << 8)) != state_word) {
        state_word = depth | (mask << 8);
        C3D_DepthTest(true, (depth & 1) ? kTests[(depth >> 1) & 7] : GPU_ALWAYS, static_cast<GPU_WRITEMASK>(mask));
    }
    if (blend_mode != blend_word) {
        blend_word = blend_mode;
        BlendState blend = blend_state(blend_mode & 0xFFFF, has_alpha, false, true);
        if (blend.enable) {
            C3D_AlphaBlend(equation(blend.operation), equation(blend.alpha_operation), factor(blend.source), factor(blend.destination),
                           factor(blend.source_alpha), factor(blend.destination_alpha));
        } else {
            C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
        }
    }
}

bool make_picture(C3D_Tex& texture, uint32_t across = kPictureAcross, uint32_t along = kPictureAlong) {
    if (!init_texture(&texture, across, along, GPU_RGB565, false)) {
        texture.data = nullptr;
        return false;
    }
    C3D_TexSetFilter(&texture, GPU_LINEAR, GPU_LINEAR);
    C3D_TexSetWrap(&texture, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    return true;
}

uint32_t picture_texel(uint32_t x, uint32_t y, uint32_t across = kPictureAcross, uint32_t along = kPictureAlong) {
    const uint32_t row = along - 1 - x;
    return ((row / 8) * (across / 8) + y / 8) * 64 + morton(y & 7, row & 7);
}

void make_pictures() {
    for (C3D_Tex& texture : g_pictures) {
        make_picture(texture);
    }
}

void blur_top(const uint8_t* shown) {
    constexpr uint32_t kAcross = kPictureAcross / kBlur;
    constexpr uint32_t kAlong = kPictureAlong / kBlur;
    if (!g_blurred.data && !make_picture(g_blurred, kAcross, kAlong)) {
        return;
    }
    uint16_t* out = static_cast<uint16_t*>(g_blurred.data);
    for (uint32_t x = 0; x < kAlong; x++) {
        for (uint32_t y = 0; y < kAcross; y++) {
            const uint32_t left = std::min(x, 400 / kBlur - 1) * kBlur;
            const uint32_t top = std::min(y, 240 / kBlur - 1) * kBlur;
            uint32_t sum[3] = {};
            for (uint32_t i = 0; i < kBlur * kBlur; i++) {
                const uint8_t* c = shown + ((left + i / kBlur) * 240 + 239 - top - i % kBlur) * 3;
                for (int k = 0; k < 3; k++) {
                    sum[k] += c[k];
                }
            }
            for (uint32_t& value : sum) {
                value /= kBlur * kBlur;
            }
            out[picture_texel(x, y, kAcross, kAlong)] = static_cast<uint16_t>((sum[2] >> 3) << 11 | (sum[1] >> 2) << 5 | sum[0] >> 3);
        }
    }
    GSPGPU_FlushDataCache(g_blurred.data, g_blurred.size);
}

void freeze_top(const uint8_t* shown) {
    blur_top(shown);
    if (!g_frozen.data && !make_picture(g_frozen)) {
        return;
    }
    uint16_t* out = static_cast<uint16_t*>(g_frozen.data);
    for (uint32_t x = 0; x < 400; x++) {
        for (uint32_t y = 0; y < 240; y++) {
            const uint8_t* c = shown + (x * 240 + 239 - y) * 3;
            out[picture_texel(x, y)] = static_cast<uint16_t>((c[2] >> 3) << 11 | (c[1] >> 2) << 5 | c[0] >> 3);
        }
    }
    GSPGPU_FlushDataCache(g_frozen.data, g_frozen.size);
    g_have_frozen = true;
}

void draw_picture(C3D_Tex& texture, C3D_RenderTarget* target, float width) {
    if (!texture.data) {
        return;
    }
    use_mode(false);
    C3D_FrameDrawOn(target);
    C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
    for (int i = 0; i < 6; i++) {
        C3D_TexEnv* env = C3D_GetTexEnv(i);
        C3D_TexEnvInit(env);
        if (i == 0) {
            C3D_TexEnvSrc(env, C3D_Both, GPU_TEXTURE0, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR);
            C3D_TexEnvFunc(env, C3D_Both, GPU_MODULATE);
        }
    }
    C3D_TexEnvBufUpdate(C3D_Both, 0);
    C3D_AlphaTest(false, GPU_ALWAYS, 0);
    plain_depth();
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
    C3D_TexBind(0, &texture);
    g_bound[0] = nullptr;
    const float down = 240.0f / kPictureAcross;
    const float along = width / kPictureAlong;
    const float corners[6][2] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}};
    Vertex* out = g_vertices + g_used;
    for (int i = 0; i < 6; i++) {
        const float x = corners[i][0];
        const float y = corners[i][1];
        out[i] = {{x * 2.0f - 1.0f, 1.0f - y * 2.0f, 0.5f, 1.0f}, {1.0f, 1.0f, 1.0f, 1.0f}, {{y * down, x * along}, {0.0f, 0.0f}, {0.0f, 0.0f}}};
    }
    C3D_DrawArrays(GPU_TRIANGLES, static_cast<int>(g_used), 6);
    g_used += 6;
    g_env_key = ~0ull;
    g_blend_word = ~0u;
    g_state_word = ~0u;
}

void forget_state() {
    g_env_key = ~0ull;
    g_blend_word = ~0u;
    g_state_word = ~0u;
}

Vertex* add_rectangle(const float color[4]) {
    static constexpr float kCorners[6][2] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}};
    Vertex* out = g_vertices + g_used;
    for (int i = 0; i < 6; i++) {
        const float x = kCorners[i][0];
        const float y = kCorners[i][1];
        out[i] = {{x * 2.0f - 1.0f, 1.0f - y * 2.0f, 0.5f, 1.0f}, {color[0], color[1], color[2], color[3]}, {{x, y}, {x, y}, {x, y}}};
    }
    return out;
}

void draw_movie() {
    static constexpr float kWhite[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    use_mode(false);
    C3D_FrameDrawOn(g_target);
    C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
    video_combiners();
    C3D_AlphaTest(false, GPU_ALWAYS, 0);
    plain_depth();
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
    Vertex* out = add_rectangle(kWhite);
    for (int u = 0; u < 3; u++) {
        const CopyTexture& plane = g_movie[u];
        C3D_TexBind(u, &g_movie[u].tex);
        g_bound[u] = nullptr;
        for (int i = 0; i < 6; i++) {
            const float x = out[i].uv[u][0];
            const float y = out[i].uv[u][1];
            out[i].uv[u][0] = plane.u0 + y * (plane.u1 - plane.u0);
            out[i].uv[u][1] = plane.v0 + x * (plane.v1 - plane.v0);
        }
    }
    C3D_DrawArrays(GPU_TRIANGLES, static_cast<int>(g_used), 6);
    g_used += 6;
    forget_state();
}

void fade_bottom() {
    if (!g_top_painted) {
        std::memset(g_fade, 0, 3);
        g_fade[3] = 255;
    }
    g_top_painted = false;
    if (g_fade[3] == 0) {
        return;
    }
    if (g_used + 6 > kMaxVertices) {
        restart_frame();
    }
    use_mode(false);
    C3D_FrameDrawOn(g_bottom);
    C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
    for (int i = 0; i < 6; i++) {
        C3D_TexEnv* env = C3D_GetTexEnv(i);
        C3D_TexEnvInit(env);
        if (i == 0) {
            C3D_TexEnvSrc(env, C3D_Both, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR);
            C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
        }
    }
    C3D_TexEnvBufUpdate(C3D_Both, 0);
    C3D_AlphaTest(false, GPU_ALWAYS, 0);
    plain_depth();
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_ONE, GPU_ZERO);
    float color[4];
    for (int k = 0; k < 4; k++) {
        color[k] = static_cast<float>(g_fade[k]) / 255.0f;
    }
    add_rectangle(color);
    C3D_DrawArrays(GPU_TRIANGLES, static_cast<int>(g_used), 6);
    g_used += 6;
    forget_state();
}

void draw_pictures() {
    g_views_before = g_views_drawn;
    g_views_drawn = 0;
    const int picture = g_picture;
    const bool pad = (g_views_before & 1u << kPadView) != 0;
    if (pad && g_blurred.data) {
        draw_picture(g_blurred, g_bottom, 400.0f);
    } else if (picture >= 0) {
        draw_picture(g_pictures[picture], g_bottom, 320.0f);
    }
    const bool menu = (g_views_before & 1u << kMenuView) != 0;
    if (menu && newest_movie()) {
        draw_movie();
        g_top_painted = true;
    } else if (menu && g_have_frozen) {
        draw_picture(g_frozen, g_target, 400.0f);
        g_top_painted = true;
    }
}

void count_draw(uint32_t vertices) {
    g_batches++;
    g_vertex_count += vertices;
    std::memset(g_fade, 0, sizeof g_fade);
    g_top_painted |= !kViews[g_view].bottom && (bp_registers()[0x41] & kWritesColor) != 0;
}

bool begin_frame() {
    if (!ready()) {
        return false;
    }
    if (!g_in_frame) {
        C3D_FrameBegin(0);
        if (g_flush_textures) {
            drop_textures();
            g_flush_textures = false;
        }
        C3D_RenderTargetClear(g_target, C3D_CLEAR_ALL, g_clear_color, g_clear_depth);
        C3D_RenderTargetClear(g_bottom, C3D_CLEAR_ALL, kBottomColor, 0xFFFF);
        C3D_FrameDrawOn(g_bottom);
        g_used = 0;
        reset_raw();
        g_queued = 0;
        g_staging_used = 0;
        g_flushed = 0;
        g_uploads = 0;
        g_view_y = g_next_view_y;
        g_view_height = g_next_view_height;
        g_frame++;
        g_in_frame = true;
        draw_pictures();
        use_view();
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

void reset_kept() {
    if (g_in_frame) {
        restart_frame();
    }
    g_mesh_used = 0;
    g_mesh_generation++;
}

void finish_frame() {}

Canvas canvas() {
    return {};
}

Canvas shared_canvas() {
    return {};
}

void set_canvas_kind(int) {}

void set_view(uint32_t view) {
    if (view == g_view || view >= kViewCount) {
        return;
    }
    g_view = view;
    g_views_drawn |= 1u << view;
    if (g_in_frame) {
        flush_pending();
        use_view();
    }
}

void freeze_top_picture() {
    g_freeze = true;
}

bool set_bottom_picture(const uint16_t* pixels) {
    if (!g_ready) {
        return false;
    }
    if (!pixels) {
        g_picture = -1;
        return true;
    }
    const int next = g_picture == 0 ? 1 : 0;
    if (!g_pictures[next].data || g_frame - g_picture_frame < kPictureIdleFrames) {
        return false;
    }
    uint16_t* out = static_cast<uint16_t*>(g_pictures[next].data);
    for (uint32_t y = 0; y < 240; y++) {
        for (uint32_t x = 0; x < 320; x++) {
            out[picture_texel(x, y)] = pixels[y * 320 + x];
        }
    }
    GSPGPU_FlushDataCache(g_pictures[next].data, g_pictures[next].size);
    g_picture_frame = g_frame;
    g_picture = next;
    return true;
}

bool top_colors(uint16_t& fill, uint16_t& band) {
    const uint8_t* shown = g_ready ? gfxGetFramebuffer(GFX_TOP, GFX_LEFT, nullptr, nullptr) : nullptr;
    if (!shown) {
        return false;
    }
    auto color = [&](uint32_t x, uint32_t y) {
        const uint8_t* c = shown + (x * 240 + 239 - y) * 3;
        return static_cast<uint16_t>((c[2] >> 3) << 11 | (c[1] >> 2) << 5 | c[0] >> 3);
    };
    fill = color(6, 20);
    band = color(6, 236);
    return true;
}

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

const CopyTexture* g_state_copies[3];

constexpr uint64_t kShadeKey = 0x5AADE00000000000ull;

bool prepare_state() {
    make_room();
    static uint64_t cached_serial = ~0ull;
    static uint32_t cached_frame = ~0u;
    static bool skipped = false;
    static bool shaded = false;
    static uint32_t shade_coord = 0;
    static bool present[3];
    static uint32_t intensity[3];
    static C3D_Tex* textures[3];
    const CopyTexture** copies = g_state_copies;
    static uint64_t key = 0;
    bool movie = movie_textures();
    if (movie || register_serial() != cached_serial || g_frame != cached_frame || shaded != g_shading) {
        shaded = g_shading;
        cached_serial = movie ? ~0ull : register_serial();
        cached_frame = g_frame;
        skipped = false;
        int units[3];
        find_units(units);
        if (shaded) {
            units[0] = find_shade(shade_coord);
            units[1] = units[2] = -1;
        }
        find_averages(units);
        for (int u = 0; u < 3; u++) {
            present[u] = true;
            intensity[u] = 0;
            textures[u] = nullptr;
            copies[u] = nullptr;
        }
        for (int u = 0; u < 3 && !skipped; u++) {
            if (movie) {
                textures[u] = &g_movie[u].tex;
                copies[u] = &g_movie[u];
            } else if (units[u] >= 0) {
                textures[u] = texture_for(static_cast<uint32_t>(units[u]), skipped, copies[u]);
            }
            present[u] = textures[u] != nullptr || units[u] < 0;
            if (copies[u]) {
                uint32_t format = describe_texture(static_cast<uint32_t>(units[u])).format;
                intensity[u] = format <= 1 ? 1 : format <= 3 ? 2 : 0;
            }
        }
        skipped = skipped || (shaded && !textures[0]);
        key = skipped ? 0 : shaded ? kShadeKey | intensity[0] << 4 | shade_coord : tev_key(present, intensity);
    }
    if (skipped) {
        return false;
    }
    if (key != g_env_key) {
        std::memcpy(g_intensity, intensity, sizeof g_intensity);
        if (shaded) {
            shade_combiners(0, shade_coord);
        } else {
            translate_tev(present);
        }
        g_env_key = key;
    }
    for (int u = 0; u < 3; u++) {
        if (textures[u] && textures[u] != g_bound[u]) {
            flush_pending();
            C3D_TexBind(u, textures[u]);
            g_bound[u] = textures[u];
        }
    }
    return true;
}

void use_mode(bool raw) {
    if (raw == g_raw_mode && !g_mesh_bound && !g_model_mode) {
        return;
    }
    flush_pending();
    g_mesh_bound = nullptr;
    g_model_mode = false;
    C3D_BindProgram(raw ? &g_raw_program : &g_program);
    C3D_SetAttrInfo(raw ? &g_raw_attributes : &g_attributes);
    C3D_SetBufInfo(raw ? &g_raw_buffers : &g_buffers);
    g_raw_mode = raw;
    g_uniforms_valid = false;
    if (!raw && g_cull != 0) {
        C3D_CullFace(GPU_CULL_NONE);
        g_cull = 0;
    }
}

RawVertex* raw_begin(uint32_t count, uint32_t coords[3], uint32_t& channel) {
    if (count == 0 || count > kMaxRawVertices || !begin_frame()) {
        return nullptr;
    }
    if (g_raw_used + count > kMaxRawVertices || g_index_used + count * 3 > kMaxRawIndices) {
        restart_frame();
    }
    if (!prepare_state()) {
        return nullptr;
    }
    for (int u = 0; u < 3; u++) {
        coords[u] = g_translation.coords[u];
    }
    channel = g_translation.channel;
    return g_raw + g_raw_used;
}

uint32_t raw_triangles(uint32_t primitive, uint32_t base, uint32_t count, uint16_t* indices) {
    uint32_t n = 0;
    auto triangle = [&](uint32_t a, uint32_t b, uint32_t c) {
        indices[n] = static_cast<uint16_t>(base + a);
        indices[n + 1] = static_cast<uint16_t>(base + b);
        indices[n + 2] = static_cast<uint16_t>(base + c);
        n += 3;
    };
    switch (primitive) {
    case 0:
    case 1:
        for (uint32_t i = 0; i + 3 < count; i += 4) {
            triangle(i, i + 1, i + 2);
            triangle(i, i + 2, i + 3);
        }
        break;
    case 2:
        for (uint32_t i = 0; i + 2 < count; i += 3) {
            triangle(i, i + 1, i + 2);
        }
        break;
    case 3:
        for (uint32_t i = 0; i + 2 < count; i++) {
            if (i & 1) {
                triangle(i + 1, i, i + 2);
            } else {
                triangle(i, i + 1, i + 2);
            }
        }
        break;
    default:
        for (uint32_t i = 1; i + 1 < count; i++) {
            triangle(0, i, i + 1);
        }
        break;
    }
    return n;
}

void raw_uniforms(const RawDraw& draw, float uniforms[kRawUniforms][4]) {
    float y_scale = static_cast<float>(kEfbHeight) / g_view_height;
    float y_shift = 1.0f - (static_cast<float>(kEfbHeight) - 2.0f * g_view_y) / g_view_height;
    for (int k = 0; k < 4; k++) {
        uniforms[0][k] = draw.rows[0][k];
        uniforms[1][k] = draw.rows[1][k] * y_scale + draw.rows[3][k] * y_shift;
        uniforms[2][k] = draw.rows[2][k];
        uniforms[3][k] = draw.rows[3][k];
        if (kViews[g_view].bottom) {
            const ViewShape& view = kViews[g_view];
            uniforms[0][k] = (uniforms[0][k] - view.x * uniforms[3][k]) * view.scale * kBottomStretch + view.place_x * uniforms[3][k];
            uniforms[1][k] = (uniforms[1][k] - view.y * uniforms[3][k]) * view.scale + view.place_y * uniforms[3][k];
        }
    }
    for (int u = 0; u < 3; u++) {
        float (*unit)[4] = uniforms + 4 + 8 * u;
        std::memcpy(unit, draw.units[u], sizeof draw.units[u]);
        if (const CopyTexture* copy = g_state_copies[u]) {
            float a0[4] = {0.0f, copy->u1 - copy->u0, copy->u0, 0.0f};
            float a1[4] = {copy->v1 - copy->v0, 0.0f, copy->v0, 0.0f};
            std::memcpy(unit[6], a0, sizeof a0);
            std::memcpy(unit[7], a1, sizeof a1);
        } else {
            float a0[4] = {1.0f, 0.0f, 0.0f, 0.0f};
            float a1[4] = {0.0f, 1.0f, 0.0f, 0.0f};
            std::memcpy(unit[6], a0, sizeof a0);
            std::memcpy(unit[7], a1, sizeof a1);
        }
    }
}

void submit_raw(const RawDraw& draw, const uint16_t* indices, uint32_t n) {
    float uniforms[kRawUniforms][4];
    raw_uniforms(draw, uniforms);
    const uint32_t* bp = bp_registers();
    uint32_t state = (bp[0x40] & 0x1F) | ((bp[0x41] & 0xFFFF) << 8) | (draw.cull << 28);
    bool same_uniforms = g_uniforms_valid && std::memcmp(uniforms, g_uniforms, sizeof uniforms) == 0;
    if (g_raw_pending_count && same_uniforms && state == g_raw_pending_state && depth_key() == g_depth_key && g_raw_pending_start + g_raw_pending_count == indices) {
        g_raw_pending_count += n;
    } else {
        flush_pending();
        apply_state();
        if (draw.cull != g_cull) {
            C3D_CullFace(draw.cull == 1 ? GPU_CULL_FRONT_CCW : draw.cull == 2 ? GPU_CULL_BACK_CCW : GPU_CULL_NONE);
            g_cull = draw.cull;
        }
        if (!same_uniforms) {
            for (uint32_t i = 0; i < kRawUniforms; i++) {
                int location = i < 4 ? g_uniform_location + static_cast<int>(i) : g_units_location + static_cast<int>(i) - 4;
                C3D_FVUnifSet(GPU_VERTEX_SHADER, location, uniforms[i][0], uniforms[i][1], uniforms[i][2], uniforms[i][3]);
            }
            std::memcpy(g_uniforms, uniforms, sizeof uniforms);
            g_uniforms_valid = true;
        }
        g_raw_pending_state = state;
        g_raw_pending_start = indices;
        g_raw_pending_count = n;
    }
}

bool is_fade(const RawDraw& draw) {
    constexpr uint32_t kPaintedColor = 0x08FFFA;
    const uint32_t* bp = bp_registers();
    return draw.count == 4 && g_view == kTopView && bp[0xC0] == kPaintedColor && (bp[0x41] & kWritesColor) != 0 && g_raw[g_raw_used].position[2] == kFadeDepth;
}

void raw_end(const RawDraw& draw) {
    if (is_fade(draw)) {
        g_batches++;
        std::memcpy(g_fade, g_raw[g_raw_used].color, sizeof g_fade);
    } else {
        count_draw(draw.count);
    }
    if (draw.cull == 3) {
        return;
    }
    uint16_t* indices = g_raw_indices + g_index_used;
    uint32_t n = raw_triangles(draw.primitive, g_raw_used, draw.count, indices);
    if (n == 0) {
        return;
    }
    use_mode(true);
    submit_raw(draw, indices, n);
    g_raw_used += draw.count;
    g_index_used += n;
}

bool begin_shade() {
    uint32_t coord = 0;
    g_shading = find_shade(coord) >= 0;
    return g_shading;
}

void end_shade() {
    g_shading = false;
}

bool mesh_begin(uint32_t coords[3], uint32_t& channel) {
    if (!begin_frame() || !prepare_state()) {
        return false;
    }
    for (int u = 0; u < 3; u++) {
        coords[u] = g_translation.coords[u];
    }
    channel = g_translation.channel;
    return true;
}

bool mesh_held(const RawMesh& mesh) {
    return mesh.generation == g_mesh_generation;
}

bool mesh_store(RawMesh& mesh, uint32_t vertices, uint32_t indices, uint32_t inputs, bool model) {
    static bool refused = false;
    if (!g_mesh_pool && !refused) {
        u32 address = 0;
        refused = R_FAILED(svcControlMemory(&address, 0, 0, kMeshPoolBytes, MEMOP_ALLOC_LINEAR, static_cast<MemPerm>(MEMPERM_READ | MEMPERM_WRITE)));
        g_mesh_pool = refused ? nullptr : reinterpret_cast<uint8_t*>(address);
        log::write("video", refused ? "no memory for the models" : "models kept in video memory");
    }
    const uint32_t stride = 16 + 8 * static_cast<uint32_t>(__builtin_popcount(inputs)) + (model ? 16 : 0);
    const size_t vertex_bytes = (static_cast<size_t>(vertices) * stride + 15) & ~size_t{15};
    const size_t bytes = (vertex_bytes + indices * sizeof(uint16_t) + 15) & ~size_t{15};
    if (!g_mesh_pool || g_mesh_used + bytes > kMeshPoolBytes) {
        return false;
    }
    mesh.vertices = g_mesh_pool + g_mesh_used;
    mesh.indices = reinterpret_cast<uint16_t*>(mesh.vertices + vertex_bytes);
    mesh.index_count = indices;
    mesh.inputs = inputs;
    mesh.stride = stride;
    mesh.model = model;
    mesh.generation = g_mesh_generation;
    g_mesh_used += bytes;
    return true;
}

void mesh_finish(RawMesh& mesh, uint32_t vertices) {
    GSPGPU_FlushDataCache(mesh.vertices, static_cast<size_t>(vertices) * mesh.stride);
    GSPGPU_FlushDataCache(mesh.indices, mesh.index_count * sizeof(uint16_t));
}

void bind_mesh(const RawMesh& mesh) {
    C3D_AttrInfo attributes;
    AttrInfo_Init(&attributes);
    AttrInfo_AddLoader(&attributes, 0, GPU_FLOAT, 3);
    AttrInfo_AddLoader(&attributes, 1, GPU_UNSIGNED_BYTE, 4);
    u64 order = 0x10;
    int loaded = 2;
    for (int u = 0; u < 3; u++) {
        if (mesh.inputs & (1u << u)) {
            AttrInfo_AddLoader(&attributes, 2 + u, GPU_FLOAT, 2);
            order |= static_cast<u64>(loaded) << (4 * loaded);
            loaded++;
        }
    }
    if (mesh.model) {
        AttrInfo_AddLoader(&attributes, 5, GPU_FLOAT, 3);
        order |= static_cast<u64>(loaded) << (4 * loaded);
        loaded++;
        AttrInfo_AddLoader(&attributes, 6, GPU_UNSIGNED_BYTE, 4);
        order |= static_cast<u64>(loaded) << (4 * loaded);
        loaded++;
    }
    for (int u = 0; u < 3; u++) {
        if (!(mesh.inputs & (1u << u))) {
            int fixed = AttrInfo_AddFixed(&attributes, 2 + u);
            C3D_FixedAttribSet(fixed, 0.0f, 0.0f, 0.0f, 1.0f);
        }
    }
    C3D_SetAttrInfo(&attributes);
    C3D_BufInfo buffers;
    BufInfo_Init(&buffers);
    BufInfo_Add(&buffers, mesh.vertices, static_cast<ptrdiff_t>(mesh.stride), loaded, order);
    C3D_SetBufInfo(&buffers);
    g_mesh_bound = mesh.vertices;
}

void mesh_draw(const RawDraw& draw, const RawMesh& mesh) {
    count_draw(draw.count);
    if (draw.cull == 3 || mesh.index_count == 0) {
        return;
    }
    if (!g_raw_mode || g_model_mode) {
        g_raw_mode = false;
        use_mode(true);
    }
    if (g_mesh_bound != mesh.vertices) {
        flush_pending();
        bind_mesh(mesh);
    }
    submit_raw(draw, mesh.indices, mesh.index_count);
}

void mesh_draw_model(const ModelDraw& draw, const RawMesh& mesh) {
    count_draw(draw.base.count);
    if (draw.base.cull == 3 || mesh.index_count == 0) {
        return;
    }
    flush_pending();
    if (!g_model_mode) {
        C3D_BindProgram(&g_model_program);
        g_model_mode = true;
        g_raw_mode = true;
        g_uniforms_valid = false;
        g_mesh_bound = nullptr;
    }
    if (g_mesh_bound != mesh.vertices) {
        bind_mesh(mesh);
    }
    apply_state();
    if (draw.base.cull != g_cull) {
        C3D_CullFace(draw.base.cull == 1 ? GPU_CULL_FRONT_CCW : draw.base.cull == 2 ? GPU_CULL_BACK_CCW : GPU_CULL_NONE);
        g_cull = draw.base.cull;
    }
    float uniforms[kRawUniforms][4];
    raw_uniforms(draw.base, uniforms);
    auto set = [](int location, const float (*values)[4], uint32_t rows) {
        for (uint32_t i = 0; i < rows; i++) {
            C3D_FVUnifSet(GPU_VERTEX_SHADER, location + static_cast<int>(i), values[i][0], values[i][1], values[i][2], values[i][3]);
        }
    };
    set(g_model_rows, uniforms, 4);
    set(g_model_units, uniforms + 4, 24);
    set(g_model_bones, draw.bones, draw.bone_rows);
    if (draw.lit) {
        set(g_model_lights, draw.lights, 12);
        set(g_model_ambient, &draw.ambient, 1);
    }
    set(g_model_pick, &draw.pick, 1);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, g_model_posed, draw.posed, 0.0f, 0.0f, 0.0f);
    C3D_BoolUnifSet(GPU_VERTEX_SHADER, g_model_lit, draw.lit);
    C3D_DrawElements(GPU_TRIANGLES, static_cast<int>(mesh.index_count), C3D_UNSIGNED_SHORT, mesh.indices);
}

void draw(const ScreenVertex* vertices, uint32_t count, const DrawSource*) {
    count_draw(count);
    if (count == 0 || count > kMaxVertices || !begin_frame()) {
        return;
    }
    if (g_used + count > kMaxVertices) {
        restart_frame();
    }
    if (!prepare_state()) {
        return;
    }
    use_mode(false);
    const CopyTexture* const* copies = g_state_copies;
    uint32_t channel = g_translation.channel;
    uint32_t c0 = g_translation.coords[0];
    uint32_t c1 = g_translation.coords[1];
    uint32_t c2 = g_translation.coords[2];
    float y_scale = static_cast<float>(kEfbHeight) / g_view_height;
    float y_shift = 1.0f - (static_cast<float>(kEfbHeight) - 2.0f * g_view_y) / g_view_height;
    Vertex* out = g_vertices + g_used;
    for (uint32_t i = 0; i < count; i++) {
        const ScreenVertex& in = vertices[i];
        float q0 = in.uv[c0][2] == 0.0f ? 1.0f : in.uv[c0][2];
        float q1 = in.uv[c1][2] == 0.0f ? 1.0f : in.uv[c1][2];
        float q2 = in.uv[c2][2] == 0.0f ? 1.0f : in.uv[c2][2];
        out[i] = {{in.x, in.y * y_scale + in.w * y_shift, in.z, in.w},
                  {in.color[channel][0], in.color[channel][1], in.color[channel][2], in.color[channel][3]},
                  {{in.uv[c0][0] / q0, in.uv[c0][1] / q0}, {in.uv[c1][0] / q1, in.uv[c1][1] / q1}, {in.uv[c2][0] / q2, in.uv[c2][1] / q2}}};
        if (kViews[g_view].bottom) {
            const ViewShape& view = kViews[g_view];
            out[i].position[0] = (out[i].position[0] - view.x * in.w) * view.scale * kBottomStretch + view.place_x * in.w;
            out[i].position[1] = (out[i].position[1] - view.y * in.w) * view.scale + view.place_y * in.w;
        }
        for (int u = 0; u < 3; u++) {
            if (const CopyTexture* copy = copies[u]) {
                float s = out[i].uv[u][0];
                float t = out[i].uv[u][1];
                out[i].uv[u][0] = copy->u0 + t * (copy->u1 - copy->u0);
                out[i].uv[u][1] = copy->v0 + s * (copy->v1 - copy->v0);
            }
        }
    }
    const uint32_t* bp = bp_registers();
    uint32_t state = (bp[0x40] & 0x1F) | ((bp[0x41] & 0xFFFF) << 8);
    if (g_pending_count && state == g_pending_state && depth_key() == g_depth_key && g_pending_start + g_pending_count == static_cast<int>(g_used)) {
        g_pending_count += static_cast<int>(count);
    } else {
        flush_pending();
        apply_state();
        g_pending_state = state;
        g_pending_start = static_cast<int>(g_used);
        g_pending_count = static_cast<int>(count);
    }
    g_used += count;
}

void write_picture(const char* path, const uint8_t* shown, uint32_t width) {
    if (std::FILE* file = std::fopen(path, "wb")) {
        const uint32_t size = 54 + width * 240 * 3;
        uint8_t header[54] = {'B', 'M'};
        const uint32_t fields[][2] = {{2, size}, {10, 54}, {14, 40}, {18, width}, {22, 240}, {26, 1 | 24 << 16}, {34, width * 240 * 3}};
        for (const auto& field : fields) {
            std::memcpy(header + field[0], &field[1], 4);
        }
        std::fwrite(header, 1, sizeof header, file);
        std::vector<uint8_t> row(width * 3);
        for (int r = 0; r < 240; ++r) {
            for (uint32_t x = 0; x < width; ++x) {
                std::memcpy(&row[x * 3], shown + (x * 240 + r) * 3, 3);
            }
            std::fwrite(row.data(), 1, row.size(), file);
        }
        std::fclose(file);
    }
}

void copy_to_framebuffer(int, int y, int, int height, bool, const CopyFilter&) {
    g_texture_copied = false;
    if (height > 0 && y >= 0 && y + height <= kEfbHeight) {
        g_next_view_y = y;
        g_next_view_height = height;
    }
    if (g_in_frame) {
        flush_pending();
        fade_bottom();
        flush_vertices();
        static u64 checked = 0;
        u8* shown = nullptr;
        u8* shown_below = nullptr;
        if (svcGetSystemTick() - checked > SYSCLOCK_ARM11) {
            checked = svcGetSystemTick();
            if (std::remove("sdmc:/pokepark2/shot.txt") == 0) {
                shown = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, nullptr, nullptr);
                shown_below = gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, nullptr, nullptr);
            }
        }
        C3D_FrameEnd(0);
        g_in_frame = false;
        if (g_freeze.exchange(false)) {
            gspWaitForPPF();
            freeze_top(gfxGetFramebuffer(GFX_TOP, GFX_LEFT, nullptr, nullptr));
        }
        if (shown) {
            gspWaitForPPF();
            write_picture("sdmc:/pokepark2/shot_bottom.bmp", shown_below, 320);
            write_picture("sdmc:/pokepark2/shot.bmp", shown, 400);
        }
    }
}

bool present_frame(void*, double) {
    return true;
}

bool read_frame(std::vector<uint32_t>&, uint32_t&, uint32_t&) {
    return false;
}

void dump_copies(const char*) {}

namespace {

constexpr uint32_t kPhotoFormat = 6;
constexpr uint32_t kPictureRows = 400;
constexpr uint32_t kPictureColumns = 240;

void write_photo(uint32_t address, uint32_t row_bytes, int left, int top) {
    constexpr uint32_t kBlock = 4;
    constexpr size_t kBytes = static_cast<size_t>(kPictureRows) * kPictureColumns * 4;
    const uint32_t blocks_down = (screenshot::kPhotoHeight + kBlock - 1) / kBlock;
    if (!guest_range_valid(address, static_cast<size_t>(row_bytes) * blocks_down)) {
        return;
    }
    const uint8_t* picture = take_staging(kBytes);
    make_room();
    flush_pending();
    flush_vertices();
    C3D_SyncTextureCopy(static_cast<u32*>(g_target->frameBuf.colorBuf), 0, reinterpret_cast<u32*>(const_cast<uint8_t*>(picture)), 0, kBytes, GX_TRANSFER_RAW_COPY(1));
    restart_frame();
    GSPGPU_InvalidateDataCache(picture, kBytes);
    for (uint32_t y = 0; y < screenshot::kPhotoHeight; y++) {
        const float down = (view_y(static_cast<float>(top + static_cast<int>(y)) + 0.5f) + 1.0f) * 0.5f * kPictureColumns;
        const uint32_t column = static_cast<uint32_t>(std::clamp(down, 0.0f, kPictureColumns - 1.0f));
        for (uint32_t x = 0; x < screenshot::kPhotoWidth; x++) {
            const float along = (view_x(static_cast<float>(left + static_cast<int>(x)) + 0.5f) + 1.0f) * 0.5f * kPictureRows;
            const uint32_t row = static_cast<uint32_t>(std::clamp(along, 0.0f, kPictureRows - 1.0f));
            const uint32_t tile = row / 8 * (kPictureColumns / 8) + column / 8;
            const uint8_t* c = picture + (tile * 64 + morton(column & 7, row & 7)) * 4;
            const uint8_t rgba[4] = {c[3], c[2], c[1], 0xFF};
            encode_texel(host(address + y / kBlock * row_bytes + x / kBlock * 64), kPhotoFormat, y % kBlock * kBlock + x % kBlock, rgba);
        }
    }
    log::write("copies", "photo written to memory at %08x", address);
}

}

void copy_to_texture(uint32_t address, uint32_t stride, int x, int y, int width, int height, bool half, uint32_t format, bool, bool depth, bool, const CopyFilter&) {
    address &= kAddressMask;
    g_copy_targets.insert(address);
    g_texture_copied = true;
    if (depth || !begin_frame()) {
        return;
    }
    float left = view_x(static_cast<float>(x));
    float right = view_x(static_cast<float>(x + width));
    float top = view_y(static_cast<float>(y));
    float bottom = view_y(static_cast<float>(y + height));
    float near_row = std::clamp((1.0f + left) * 0.5f * 400.0f, 0.0f, 400.0f);
    float far_row = std::clamp((1.0f + right) * 0.5f * 400.0f, 0.0f, 400.0f);
    uint32_t first_tile = static_cast<uint32_t>(near_row) / 8;
    uint32_t last_tile = std::max(first_tile + 1, std::min<uint32_t>(50, (static_cast<uint32_t>(far_row) + 7) / 8));
    uint32_t rows = fitted_side((last_tile - first_tile) * 8, 512);
    auto found = g_copy_textures.find(address);
    if (found != g_copy_textures.end() && found->second.rows < rows) {
        flush_pending();
        unbind(&found->second.tex);
        C3D_TexDelete(&found->second.tex);
        g_copy_textures.erase(found);
        found = g_copy_textures.end();
    }
    if (found == g_copy_textures.end()) {
        CopyTexture entry{};
        auto allocate = [&] {
            return init_texture(&entry.tex, 256, rows, GPU_RGBA8, true);
        };
        while (g_copy_textures.size() >= kMaxCopyTextures || !allocate()) {
            auto oldest = g_copy_textures.end();
            for (auto it = g_copy_textures.begin(); it != g_copy_textures.end(); ++it) {
                if (it->second.used + 1 < g_frame && (oldest == g_copy_textures.end() || it->second.used < oldest->second.used)) {
                    oldest = it;
                }
            }
            if (oldest == g_copy_textures.end()) {
                return;
            }
            flush_pending();
            unbind(&oldest->second.tex);
            C3D_TexDelete(&oldest->second.tex);
            g_copy_textures.erase(oldest);
        }
        entry.rows = rows;
        C3D_TexSetFilter(&entry.tex, GPU_LINEAR, GPU_LINEAR);
        C3D_TexSetWrap(&entry.tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
        found = g_copy_textures.emplace(address, entry).first;
    }
    CopyTexture& copy = found->second;
    copy.used = g_frame;
    float base = static_cast<float>(first_tile * 8);
    float height_texels = static_cast<float>(copy.rows);
    copy.u0 = (top + 1.0f) * 0.5f * 240.0f / 256.0f;
    copy.u1 = (bottom + 1.0f) * 0.5f * 240.0f / 256.0f;
    copy.v0 = 1.0f - ((1.0f + left) * 0.5f * 400.0f - base) / height_texels;
    copy.v1 = 1.0f - ((1.0f + right) * 0.5f * 400.0f - base) / height_texels;
    make_room();
    flush_pending();
    flush_vertices();
    C3D_SyncTextureCopy(static_cast<u32*>(g_target->frameBuf.colorBuf) + first_tile * 1920, GX_BUFFER_DIM(480, 0), static_cast<u32*>(copy.tex.data), GX_BUFFER_DIM(480, 32),
                        7680 * (last_tile - first_tile), GX_TRANSFER_RAW_COPY(1));
    g_queued += 2;
    unbind(&copy.tex);
    if (!half && format == kPhotoFormat && width == static_cast<int>(screenshot::kPhotoWidth) && height == static_cast<int>(screenshot::kPhotoHeight)) {
        constexpr uint32_t kRecurringFrames = 2;
        static uint32_t taken = 0;
        const bool recurring = g_frame - taken <= kRecurringFrames;
        taken = g_frame;
        if (!recurring) {
            write_photo(address, stride * 32, x, y);
        }
    }
}

void invalidate_textures() {}

void clear_rectangle(int x, int y, int width, int height) {
    if (g_used + 6 > kMaxVertices) {
        restart_frame();
    }
    make_room();
    flush_pending();
    for (int i = 0; i < 6; i++) {
        C3D_TexEnv* env = C3D_GetTexEnv(i);
        C3D_TexEnvInit(env);
        if (i == 0) {
            C3D_TexEnvSrc(env, C3D_Both, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR);
            C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
        }
    }
    C3D_TexEnvBufUpdate(C3D_Both, 0);
    C3D_AlphaTest(false, GPU_ALWAYS, 0);
    plain_depth();
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
    float left = view_x(static_cast<float>(x));
    float right = view_x(static_cast<float>(x + width));
    float top = view_y(static_cast<float>(y));
    float bottom = view_y(static_cast<float>(y + height));
    float r = static_cast<float>(g_clear_color >> 24) / 255.0f;
    float g = static_cast<float>((g_clear_color >> 16) & 0xFF) / 255.0f;
    float b = static_cast<float>((g_clear_color >> 8) & 0xFF) / 255.0f;
    const float corners[6][2] = {{left, top}, {right, top}, {right, bottom}, {left, top}, {right, bottom}, {left, bottom}};
    Vertex* out = g_vertices + g_used;
    for (int i = 0; i < 6; i++) {
        out[i] = {{corners[i][0], corners[i][1], 0.5f, 1.0f}, {r, g, b, static_cast<float>(g_clear_color & 0xFF) / 255.0f}, {{0.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, 0.0f}}};
    }
    C3D_DrawArrays(GPU_TRIANGLES, static_cast<int>(g_used), 6);
    g_used += 6;
    g_env_key = ~0ull;
    g_blend_word = ~0u;
    g_state_word = ~0u;
}

void clear(int x, int y, int width, int height) {
    const uint32_t* bp = bp_registers();
    g_clear_color = ((bp[0x4F] & 0xFF) << 24) | ((bp[0x50] >> 8 & 0xFF) << 16) | ((bp[0x50] & 0xFF) << 8) | ((bp[0x43] & 7) == 1 ? (bp[0x4F] >> 8) & 0xFF : 0xFF);
    g_clear_depth = bp[0x51] & 0xFFFFFF;
    bool partial = g_texture_copied && (x > 0 || y > 0 || x + width < kEfbWidth - 8 || y + height < 448);
    g_texture_copied = false;
    if (!g_in_frame) {
        return;
    }
    if (partial) {
        clear_rectangle(x, y, width, height);
        return;
    }
    flush_pending();
    flush_vertices();
    C3D_RenderTargetClear(g_target, C3D_CLEAR_ALL, g_clear_color, g_clear_depth);
}

}
