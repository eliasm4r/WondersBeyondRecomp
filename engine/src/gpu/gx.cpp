#include "wp/gx.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#include <time.h>
#endif
#ifdef __APPLE__
#include <mach/mach.h>
#endif
#if defined(WP_SWITCH_PERF_DIAGNOSTICS) || defined(__SWITCH2__)
#include <switch.h>
#include <limits>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <condition_variable>
#include <cstring>
#include <map>
#include <string>
#include <deque>
#include <filesystem>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "gx_render_common.h"
#include "vertex_columns.h"
#include "vertex_format.h"
#include "wp/auto_setup.h"
#include "wp/ghosts.h"
#include "wp/gx_lighting.h"
#include "wp/gx_render.h"
#include "wp/gx_state.h"
#include "wp/log.h"
#include "wp/memory.h"
#include "wp/written.h"
#include "wp/perf.h"
#include "wp/host_stacks.h"
#include "wp/profile.h"
#include "wp/settings.h"
#include "wp/video.h"
#include "wp/switch_diagnostics.h"
#include "wp/big_stack.h"
#include "wp/switch_profiler.h"

#ifdef _WIN32
#define PSAPI_VERSION 2
#include <psapi.h>
#endif

namespace wp::gx {

namespace {

constexpr size_t kFlushThreshold = 1u << 20;
constexpr size_t kMaxQueuedBytes = size_t{64} << 20;
std::atomic<size_t> g_queued_bytes{0};
std::atomic<bool> g_screen_hidden{false};
std::atomic<bool> g_drawing_skipped{false};

void publish_performance(double fps, double game_fps, double seconds, double game_thread, double gpu_thread) {
    static const settings::LiveNumber scale("video.scale", "WP_SCALE");
    static const settings::LiveFlag vsync("video.vsync", nullptr);
    perf::Sample sample;
    sample.fps = fps;
    sample.frame_ms = fps > 0.0 ? 1000.0 / fps : -1.0;
    sample.game_fps = game_fps;
    uint32_t late = render::take_late_frames();
    sample.late_per_second = render::interpolating() ? late / seconds : -1.0;
    sample.game_thread_percent = game_thread;
    sample.gpu_thread_percent = gpu_thread;
    perf::SystemFigures system = perf::system_figures();
    sample.cpu_percent = system.cpu_percent;
    sample.gpu_percent = system.gpu_percent;
    sample.gpu_ms = system.gpu_process_percent >= 0.0 && fps > 0.0 ? system.gpu_process_percent * 10.0 / fps : -1.0;
    sample.ram_used_gb = system.ram_used_gb;
    sample.ram_total_gb = system.ram_total_gb;
    render::GpuFigures gpu = render::gpu_figures();
    sample.vram_used_gb = gpu.vram_used_gb;
    sample.vram_total_gb = gpu.vram_total_gb;
    sample.gpu_name = gpu.adapter;
    sample.render_width = gpu.width;
    sample.render_height = gpu.height;
    sample.refresh_hz = gpu.refresh_hz;
    sample.cpu_name = perf::cpu_name();
    sample.api = render::api_name();
    sample.scale = scale() == 0 ? render::auto_scale() : scale();
    sample.vsync = vsync();
    perf::publish(sample);
    auto_setup::step(sample);
}

size_t private_memory_mb() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX counters{};
    counters.cb = sizeof counters;
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof counters)) {
        return counters.PrivateUsage >> 20;
    }
    return 0;
#elif defined(__SWITCH__)
    // There is no /proc: looking for the file on the SD card froze the picture for up to 0.3 s.
    return 0;
#else
    std::FILE* file = std::fopen("/proc/self/statm", "r");
    unsigned long long pages = 0;
    unsigned long long resident = 0;
    if (file) {
        if (std::fscanf(file, "%llu %llu", &pages, &resident) != 2) {
            resident = 0;
        }
        std::fclose(file);
    }
    return static_cast<size_t>(resident * 4096ull >> 20);
#endif
}
constexpr uint8_t kCommandNop = 0x00;
constexpr uint8_t kCommandLoadCp = 0x08;
constexpr uint8_t kCpRightAnchor = 0xF0;
constexpr uint8_t kCommandLoadXf = 0x10;
constexpr uint8_t kCommandCallList = 0x40;
constexpr uint8_t kCommandMetrics = 0x44;
constexpr uint8_t kCommandInvalidate = 0x48;
constexpr uint8_t kCommandLoadBp = 0x61;
constexpr uint8_t kCommandDrawMask = 0x80;
constexpr uint32_t kBpMask = 0xFE;
constexpr uint32_t kBpCopyExecute = 0x52;
constexpr uint32_t kBpLoadTlut = 0x65;
constexpr uint32_t kBpInvalidateTexture = 0x66;
constexpr uint32_t kCpFifoBaseLow = 0xCC000020;
constexpr uint32_t kPiFifoBase = 0xCC00300C;
constexpr uint32_t kPiFifoEnd = 0xCC003010;
constexpr uint32_t kPiFifoWritePointer = 0xCC003014;
constexpr uint32_t kCpControl = 0xCC000002;
constexpr uint32_t kPeControl = 0xCC00100A;
constexpr uint16_t kPeTokenEnable = 0x0001;
constexpr uint16_t kPeFinishEnable = 0x0002;
constexpr uint16_t kPeFinishClear = 0x0008;
constexpr uint32_t kPeToken = 0xCC00100E;
constexpr uint32_t kCpFifoEndLow = 0xCC000024;
constexpr uint32_t kCpDistanceLow = 0xCC000030;
constexpr uint32_t kCpWritePointerLow = 0xCC000034;
constexpr uint32_t kCpReadPointerLow = 0xCC000038;
constexpr uint16_t kCpReadEnable = 0x0001;
constexpr uint16_t kCpLinkEnable = 0x0010;
constexpr unsigned kGatherPipeSize = 32;
constexpr uint32_t kFifoPointerMask = 0x03FFFFE0;
constexpr uint32_t kFifoPhysicalMask = 0x03FFFFFF;
constexpr uint32_t kCopyToFramebuffer = 1u << 14;
constexpr uint32_t kBpDrawDone = 0x45;
constexpr uint32_t kBpToken = 0x47;
constexpr uint32_t kBpTokenInterrupt = 0x48;
static_assert(kBpTokenInterrupt == kPipeTokenRegister);
constexpr uint32_t kCopyClear = 1u << 11;
constexpr uint32_t kPixelFormatRgba6Z24 = 1;
constexpr uint32_t kPixelFormatZ24 = 3;
constexpr uint32_t kXfSize = 0x1100;
constexpr uint32_t kArrayCount = 16;
constexpr uint32_t kRamBase = 0x80000000;
constexpr uint32_t kArrayAddressMask = 0x1FFFFFFF;
constexpr float kViewportOffset = 342.0f;
constexpr float kEfbWidth = 640.0f;
constexpr float kEfbHeight = 528.0f;
constexpr float kPictureHeight = 456.0f;
constexpr float kWorldFar = 2000.0f;
constexpr float kLayoutScale = 2.4142136f;
constexpr float kLayoutNear = -580.5f;
constexpr float kLayoutFar = -578.3f;
constexpr float kFlatDepth = 0.001f;
constexpr float kScreenAspect = 9.0f / 16.0f;
constexpr float kScreenAspectSlack = 0.01f;
constexpr uint32_t kSmallDraw = 4;
constexpr uint32_t kMeasuredVertices = 64;
constexpr float kDepthRange = 16777215.0f;
constexpr int kMaxLoggedCopies = 60;
constexpr double kSlowFrameMs = 40.0;

struct Statistics {
    uint32_t draws = 0;
    uint32_t vertices = 0;
    uint32_t bp_writes = 0;
    uint32_t cp_writes = 0;
    uint32_t xf_words = 0;
    uint32_t lists = 0;
    uint32_t unknown = 0;
};

struct Vertex {
    float position[3];
    float normal[3];
    uint8_t color[2][4];
    float texture[kTexCoordCount][2];
    uint32_t position_matrix;
    uint32_t texture_matrix[kTexCoordCount];
};

std::vector<uint8_t> g_fifo;
uint32_t g_vcd_low = 0;
uint32_t g_vcd_high = 0;
uint32_t g_vat[3][8] = {};
uint32_t g_array_base[kArrayCount] = {};
uint32_t g_array_stride[kArrayCount] = {};
uint32_t g_bp[256] = {};
uint32_t g_konst[8] = {};
uint32_t g_bp_mask = 0xFFFFFF;
uint32_t g_xf[kXfSize] = {};
Statistics g_stats;
int g_logged_copies = 0;
int g_copy_total = 0;
std::atomic<uint64_t> g_frames_drawn{0};
int g_log_from = std::getenv("WP_LOG_FROM") ? std::atoi(std::getenv("WP_LOG_FROM")) : 0;
const char* g_log_level = std::getenv("WP_LOG_GX");
bool g_log = g_log_level != nullptr;
bool g_seen_register[3][0x1100] = {};

void note_register(int kind, uint32_t index, uint32_t value) {
    if (g_log && index < 0x1100 && !g_seen_register[kind][index]) {
        g_seen_register[kind][index] = true;
        log::write("gx", "register %s %04x first value %08x", kind == 0 ? "bp" : (kind == 1 ? "cp" : "xf"), index, value);
    }
}

bool g_log_draws = g_log_level != nullptr && g_log_level[0] == '2';
int g_logged_draws = 0;
bool g_right_anchor = false;
int g_logged_prepared = 0;
bool g_render_enabled = std::getenv("WP_NO_RENDER") == nullptr;
bool g_log_fps = std::getenv("WP_LOG_FPS") != nullptr;
int g_frames = 0;
std::chrono::steady_clock::time_point g_fps_start = std::chrono::steady_clock::now();
FILE* g_capture = nullptr;
int g_capture_index = 0;
int g_capture_draws = 0;
bool g_capture_first = true;
uint32_t g_captured_bp[256] = {};
uint32_t g_captured_konst[8] = {};
uint32_t g_captured_xf[kXfSize] = {};
char g_capture_name[64] = {};

float xf_float(uint32_t index) {
    return bits_to_float(g_xf[index]);
}

Layout build_layout(uint32_t vat) {
    Layout layout;
    uint32_t a = g_vat[0][vat];
    uint32_t b = g_vat[1][vat];
    uint32_t c = g_vat[2][vat];
    layout.position_matrix = (g_vcd_low & 1) != 0;
    layout.texture_matrices = (g_vcd_low >> 1) & 0xFF;
    layout.position.mode = (g_vcd_low >> 9) & 3;
    layout.position.components = (a & 1) ? 3 : 2;
    layout.position.format = (a >> 1) & 7;
    layout.position.shift = (a >> 4) & 31;
    layout.position.direct_size = layout.position.components * component_size(layout.position.format);
    layout.normal.mode = (g_vcd_low >> 11) & 3;
    layout.normal.components = (a & 0x200) ? 9 : 3;
    layout.normal.format = (a >> 10) & 7;
    layout.normal.direct_size = layout.normal.components * component_size(layout.normal.format);
    layout.color[0].mode = (g_vcd_low >> 13) & 3;
    layout.color[0].components = ((a >> 13) & 1) ? 4 : 3;
    layout.color[0].format = (a >> 14) & 7;
    layout.color[0].direct_size = color_size(layout.color[0].format);
    layout.color[1].mode = (g_vcd_low >> 15) & 3;
    layout.color[1].components = ((a >> 17) & 1) ? 4 : 3;
    layout.color[1].format = (a >> 18) & 7;
    layout.color[1].direct_size = color_size(layout.color[1].format);
    uint32_t counts[8] = {(a >> 21) & 1, b & 1, (b >> 9) & 1, (b >> 18) & 1, (b >> 27) & 1, (c >> 5) & 1, (c >> 14) & 1, (c >> 23) & 1};
    uint32_t formats[8] = {(a >> 22) & 7, (b >> 1) & 7, (b >> 10) & 7, (b >> 19) & 7, (b >> 28) & 7, (c >> 6) & 7, (c >> 15) & 7, (c >> 24) & 7};
    uint32_t shifts[8] = {(a >> 25) & 31, (b >> 4) & 31, (b >> 13) & 31, (b >> 22) & 31, c & 31, (c >> 9) & 31, (c >> 18) & 31, (c >> 27) & 31};
    for (uint32_t i = 0; i < kTexCoordCount; i++) {
        Element& element = layout.texture[i];
        element.mode = (g_vcd_high >> (2 * i)) & 3;
        element.components = counts[i] + 1;
        element.format = formats[i];
        element.shift = shifts[i];
        element.direct_size = element.components * component_size(element.format);
    }
    uint32_t size = layout.position_matrix ? 1 : 0;
    size += __builtin_popcount(layout.texture_matrices);
    size += element_size(layout.position);
    size += element_size(layout.normal);
    size += element_size(layout.color[0]);
    size += element_size(layout.color[1]);
    for (const Element& element : layout.texture) {
        size += element_size(element);
    }
    layout.size = size;
    return layout;
}

uint64_t g_format_serial = 1; // Changes with every register that describes vertices.

struct CachedLayout {
    uint64_t serial = 0;
    uint32_t key[5] = {};
    bool valid = false;
    Layout layout;
};

const Layout& make_layout(uint32_t vat) {
    static CachedLayout cache[8];
    CachedLayout& entry = cache[vat];
    if (entry.serial == g_format_serial) {
        return entry.layout;
    }
    entry.serial = g_format_serial;
    uint32_t key[5] = {g_vat[0][vat], g_vat[1][vat], g_vat[2][vat], g_vcd_low, g_vcd_high};
    if (!entry.valid || std::memcmp(entry.key, key, sizeof key) != 0) {
        std::memcpy(entry.key, key, sizeof key);
        entry.layout = build_layout(vat);
        entry.valid = true;
    }
    return entry.layout;
}

const std::array<float, 256> kUnit = [] {
    std::array<float, 256> table{};
    for (int i = 0; i < 256; i++) {
        table[i] = static_cast<float>(i) / 255.0f;
    }
    return table;
}();

VertexArray g_arrays[kArrayCount];
uint32_t g_default_texture_matrix[kTexCoordCount];

void begin_vertex_arrays() {
    for (uint32_t i = 0; i < kArrayCount; i++) {
        uint32_t address = kRamBase | (g_array_base[i] & kArrayAddressMask);
        g_arrays[i].address = address;
        g_arrays[i].stride = g_array_stride[i];
        g_arrays[i].base = host(address);
    }
    for (uint32_t i = 0; i < kTexCoordCount; i++) {
        g_default_texture_matrix[i] = i < 4 ? (g_xf[0x1018] >> (6 + 6 * i)) & 0x3F : (g_xf[0x1019] >> (6 * (i - 4))) & 0x3F;
    }
}

const uint8_t* array_element_live(uint32_t array, uint32_t index) {
    uint32_t address = kRamBase | (g_array_base[array] & kArrayAddressMask);
    size_t offset = static_cast<size_t>(index) * g_array_stride[array];
    if (!render::guest_range_valid(address + offset, kArrayReadMargin)) {
        static const uint8_t zeros[kArrayReadMargin] = {};
        return zeros;
    }
    return host(address) + offset;
}

const uint8_t* array_element(uint32_t array, uint32_t index) {
    const VertexArray& state = g_arrays[array];
    size_t offset = static_cast<size_t>(index) * state.stride;
    if (static_cast<size_t>((state.address + offset) & kAddressMask) + kArrayReadMargin > kPhysicalSize) {
        static const uint8_t zeros[kArrayReadMargin] = {};
        return zeros;
    }
    return state.base + offset;
}

const uint8_t* fetch(const Element& element, uint32_t array, const uint8_t*& stream) {
    if (element.mode == kDirect) {
        const uint8_t* p = stream;
        stream += element.direct_size;
        return p;
    }
    uint32_t index;
    if (element.mode == kIndex8) {
        index = stream[0];
        stream += 1;
    } else {
        index = be16(stream);
        stream += 2;
    }
    return array_element(array, index);
}

void decode_vertex(const Layout& layout, const uint8_t*& stream, Vertex& vertex) {
    if (layout.position_matrix) {
        vertex.position_matrix = stream[0] & 0x3F;
        stream++;
    }
    for (uint32_t i = 0; i < kTexCoordCount; i++) {
        if (layout.texture_matrices & (1u << i)) {
            vertex.texture_matrix[i] = stream[0] & 0x3F;
            stream++;
        }
    }
    if (layout.position.mode != kNone) {
        const uint8_t* p = fetch(layout.position, 0, stream);
        uint32_t step = component_size(layout.position.format);
        for (uint32_t i = 0; i < layout.position.components; i++) {
            vertex.position[i] = read_number(p + i * step, layout.position.format, layout.position.shift);
        }
    }
    if (layout.normal.mode != kNone) {
        const uint8_t* p = fetch(layout.normal, 1, stream);
        uint32_t step = component_size(layout.normal.format);
        vertex.normal[0] = read_normal_component(p, layout.normal.format);
        vertex.normal[1] = read_normal_component(p + step, layout.normal.format);
        vertex.normal[2] = read_normal_component(p + 2 * step, layout.normal.format);
    }
    for (uint32_t k = 0; k < 2; k++) {
        if (layout.color[k].mode != kNone) {
            read_color(fetch(layout.color[k], 2 + k, stream), layout.color[k].format, vertex.color[k]);
        }
    }
    for (uint32_t k = 0; k < kTexCoordCount; k++) {
        const Element& element = layout.texture[k];
        if (element.mode != kNone) {
            const uint8_t* p = fetch(element, 4 + k, stream);
            uint32_t step = component_size(element.format);
            for (uint32_t i = 0; i < element.components && i < 2; i++) {
                vertex.texture[k][i] = read_number(p + i * step, element.format, element.shift);
            }
        }
    }
}

void begin_vertex(Vertex& vertex) {
    std::memset(&vertex, 0, sizeof vertex);
    vertex.normal[2] = 1.0f;
    for (uint32_t k = 0; k < 2; k++) {
        uint32_t material = g_xf[0x100C + k];
        for (uint32_t i = 0; i < 4; i++) {
            vertex.color[k][i] = static_cast<uint8_t>(material >> (24 - 8 * i));
        }
    }
    vertex.position_matrix = g_xf[0x1018] & 0x3F;
    std::memcpy(vertex.texture_matrix, g_default_texture_matrix, sizeof vertex.texture_matrix);
}


struct ColorState {
    bool lit;
    bool from_vertex[2][2];
    uint8_t material[2][4];
};

ColorState g_colors;

void begin_colors() {
    g_colors.lit = ((g_xf[0x100E] | g_xf[0x100F] | g_xf[0x1010] | g_xf[0x1011]) & 2) != 0;
    for (uint32_t k = 0; k < 2; k++) {
        g_colors.from_vertex[k][0] = (g_xf[0x100E + k] & 1) != 0;
        g_colors.from_vertex[k][1] = (g_xf[0x1010 + k] & 1) != 0;
        for (uint32_t i = 0; i < 4; i++) {
            g_colors.material[k][i] = static_cast<uint8_t>(g_xf[0x100C + k] >> (24 - 8 * i));
        }
    }
}

void color_bytes(const Vertex& vertex, const float* eye, uint8_t result[2][4]) {
    if (g_colors.lit) {
        float normal[3];
        lighting::transform_normal(g_xf, vertex.position_matrix, vertex.normal, normal);
        lighting::light_channels(eye, normal, vertex.color, result);
    } else {
        for (uint32_t k = 0; k < 2; k++) {
            const uint8_t* color = g_colors.from_vertex[k][0] ? vertex.color[k] : g_colors.material[k];
            result[k][0] = color[0];
            result[k][1] = color[1];
            result[k][2] = color[2];
            result[k][3] = g_colors.from_vertex[k][1] ? vertex.color[k][3] : g_colors.material[k][3];
        }
    }
}

void rasterize_colors(const Vertex& vertex, const float* eye, float out[2][4]) {
    uint8_t result[2][4];
    color_bytes(vertex, eye, result);
    for (uint32_t k = 0; k < 2; k++) {
        for (uint32_t i = 0; i < 4; i++) {
            out[k][i] = kUnit[result[k][i]];
        }
    }
}


void transform_position(const Vertex& vertex, float* eye) {
    uint32_t base = vertex.position_matrix * 4;
    const float x = vertex.position[0];
    const float y = vertex.position[1];
    const float z = vertex.position[2];
    for (uint32_t row = 0; row < 3; row++) {
        eye[row] = xf_float(base + row * 4) * x + xf_float(base + row * 4 + 1) * y + xf_float(base + row * 4 + 2) * z +
                   xf_float(base + row * 4 + 3);
    }
}

struct TexGenUnit {
    uint32_t source;
    bool projected;
    bool abc1;
    uint32_t post;
};

struct TexGenState {
    uint32_t count;
    bool dual;
    TexGenUnit unit[kTexCoordCount];
};

TexGenState g_texgen;

void begin_texture_coordinates() {
    g_texgen.count = std::min<uint32_t>(g_bp[0x00] & 15, kTexCoordCount);
    g_texgen.dual = (g_xf[0x1012] & 1) != 0;
    for (uint32_t i = 0; i < g_texgen.count; i++) {
        uint32_t info = g_xf[0x1040 + i];
        g_texgen.unit[i].source = (info >> 7) & 31;
        g_texgen.unit[i].projected = ((info >> 1) & 1) != 0;
        g_texgen.unit[i].abc1 = ((info >> 2) & 1) != 0;
        g_texgen.unit[i].post = g_xf[0x1050 + i];
    }
}

void generate_texture_coordinates(const Vertex& vertex, float out[8][3]) {
    const bool dual = g_texgen.dual;
    for (uint32_t i = 0; i < g_texgen.count; i++) {
        const TexGenUnit& unit = g_texgen.unit[i];
        uint32_t source = unit.source;
        float input[3] = {0, 0, 1};
        if (source == 0) {
            input[0] = vertex.position[0];
            input[1] = vertex.position[1];
            input[2] = vertex.position[2];
        } else if (source == 1) {
            input[0] = vertex.normal[0];
            input[1] = vertex.normal[1];
            input[2] = vertex.normal[2];
        } else if (source >= 5 && source < 13) {
            input[0] = vertex.texture[source - 5][0];
            input[1] = vertex.texture[source - 5][1];
        }
        if (!unit.abc1) {
            input[2] = 1.0f;
        }
        uint32_t base = vertex.texture_matrix[i] * 4;
        float coord[3];
        for (uint32_t row = 0; row < 3; row++) {
            uint32_t r = base + row * 4;
            coord[row] = xf_float(r) * input[0] + xf_float(r + 1) * input[1] + xf_float(r + 2) * input[2] + xf_float(r + 3);
        }
        if (!unit.projected) {
            coord[2] = 1.0f;
        }
        if (dual) {
            uint32_t post = unit.post;
            if ((post >> 8) & 1) {
                float length = std::sqrt(coord[0] * coord[0] + coord[1] * coord[1] + coord[2] * coord[2]);
                if (length > 0.0f) {
                    coord[0] /= length;
                    coord[1] /= length;
                    coord[2] /= length;
                }
            }
            uint32_t post_base = 0x500 + (post & 0x3F) * 4;
            float result[3];
            for (uint32_t row = 0; row < 3; row++) {
                uint32_t r = post_base + row * 4;
                result[row] = xf_float(r) * coord[0] + xf_float(r + 1) * coord[1] + xf_float(r + 2) * coord[2] + xf_float(r + 3);
            }
            coord[0] = result[0];
            coord[1] = result[1];
            coord[2] = result[2];
        }
        if (coord[2] == 0.0f) {
            coord[0] = std::clamp(coord[0] / 2.0f, -1.0f, 1.0f);
            coord[1] = std::clamp(coord[1] / 2.0f, -1.0f, 1.0f);
            coord[2] = 1.0f;
        }
        out[i][0] = coord[0];
        out[i][1] = coord[1];
        out[i][2] = coord[2];
    }
}

struct ProjectionState {
    float a, b, c, d, e, f;
    bool orthographic;
    float x_scale, x_offset, y_scale, y_offset, z_scale, z_offset;
};

ProjectionState g_projection;
float g_canvas_width = kEfbWidth;
float g_canvas_height = kEfbHeight;

void begin_projection() {
    g_projection.a = xf_float(0x1020);
    g_projection.b = xf_float(0x1021);
    g_projection.c = xf_float(0x1022);
    g_projection.d = xf_float(0x1023);
    g_projection.e = xf_float(0x1024);
    g_projection.f = xf_float(0x1025);
    g_projection.orthographic = g_xf[0x1026] != 0;
    g_projection.x_scale = 2.0f * xf_float(0x101A) / kEfbWidth;
    g_projection.x_offset = 2.0f * (xf_float(0x101D) - kViewportOffset) / kEfbWidth - 1.0f;
    g_projection.y_scale = -2.0f * xf_float(0x101B) / kEfbHeight;
    g_projection.y_offset = 1.0f - 2.0f * (xf_float(0x101E) - kViewportOffset) / kEfbHeight;
    g_projection.z_scale = xf_float(0x101C);
    g_projection.z_offset = xf_float(0x101F);
}

bool project(const float* eye, float* screen) {
    const ProjectionState& p = g_projection;
    float x, y, z, w;
    if (p.orthographic) {
        x = p.a * eye[0] + p.b;
        y = p.c * eye[1] + p.d;
        z = p.e * eye[2] + p.f;
        w = 1.0f;
    } else {
        x = p.a * eye[0] + p.b * eye[2];
        y = p.c * eye[1] + p.d * eye[2];
        z = p.e * eye[2] + p.f;
        w = -eye[2];
    }
    screen[0] = x * p.x_scale + w * p.x_offset;
    screen[1] = y * p.y_scale + w * p.y_offset;
#if defined(_WIN32) && !defined(WP_OPENGL)
    screen[2] = (w * (kDepthRange - p.z_offset) - z * p.z_scale) / kDepthRange;
#else
    screen[2] = (z * p.z_scale + w * p.z_offset) / kDepthRange;
#endif
    screen[3] = w;
    return std::isfinite(screen[0]) && std::isfinite(screen[1]) && std::isfinite(screen[2]) && std::isfinite(w);
}

struct Prepared {
    ScreenVertex vertex;
    bool valid;
};

void prepare(const Vertex& vertex, Prepared& prepared) {
    std::memset(&prepared.vertex, 0, sizeof prepared.vertex);
    float eye[3];
    transform_position(vertex, eye);
    float screen[4] = {0, 0, 0, 1};
    prepared.valid = project(eye, screen);
    prepared.vertex.x = screen[0];
    prepared.vertex.y = screen[1];
    prepared.vertex.z = screen[2];
    prepared.vertex.w = screen[3];
    rasterize_colors(vertex, eye, prepared.vertex.color);
    generate_texture_coordinates(vertex, prepared.vertex.uv);
}


bool culled(const ScreenVertex& a, const ScreenVertex& b, const ScreenVertex& c) {
    uint32_t mode = (g_bp[0x00] >> 14) & 3;
    if (mode == 0) {
        return false;
    }
    if (mode == 3) {
        return true;
    }
    const float pa[3] = {a.x, a.y, a.w};
    const float pb[3] = {b.x, b.y, b.w};
    const float pc[3] = {c.x, c.y, c.w};
    bool front = facing_area(pa, pb, pc) < 0.0;
    return mode == 1 ? !front : front;
}

bool g_recording = false;
bool g_in_list = false;

struct alignas(64) DrawOutput {
    std::vector<ScreenVertex> triangles;
    std::vector<uint16_t> source_of;
    std::vector<std::array<float, 4>> positions;
    render::DrawSource source;
    const Prepared* prepared = nullptr;
    bool recorded = false;
};

void emit_triangle(DrawOutput& out, const Prepared& a, const Prepared& b, const Prepared& c) {
    if (!a.valid || !b.valid || !c.valid || culled(a.vertex, b.vertex, c.vertex)) {
        return;
    }
    out.triangles.push_back(a.vertex);
    out.triangles.push_back(b.vertex);
    out.triangles.push_back(c.vertex);
    if (g_recording) {
        out.source_of.push_back(static_cast<uint16_t>(&a - out.prepared));
        out.source_of.push_back(static_cast<uint16_t>(&b - out.prepared));
        out.source_of.push_back(static_cast<uint16_t>(&c - out.prepared));
    }
}

uint64_t draw_key(uint8_t command, uint32_t count, const Layout& layout, const uint8_t* data) {
    uint32_t vat = command & 7;
    uint64_t words[8] = {command | (static_cast<uint64_t>(count) << 8), g_vcd_low | (static_cast<uint64_t>(g_vcd_high) << 32), g_vat[0][vat],
                         g_vat[1][vat] | (static_cast<uint64_t>(g_vat[2][vat]) << 32), g_bp[0x94], g_bp[0x88], 0, 0};
    uint64_t hash = 0x9E3779B97F4A7C15ull;
    auto mix = [&hash](uint64_t value) {
        hash = (hash ^ value) * 0xFF51AFD7ED558CCDull;
        hash ^= hash >> 32;
    };
    for (uint64_t word : words) {
        mix(word);
    }
    if (layout.position.mode == kIndex8 || layout.position.mode == kIndex16) {
        size_t bytes = static_cast<size_t>(count) * layout.size;
        size_t i = 0;
        for (; i + 8 <= bytes; i += 8) {
            uint64_t word;
            std::memcpy(&word, data + i, 8);
            mix(word);
        }
        for (; i < bytes; i++) {
            mix(data[i] | 0x100);
        }
    }
    return hash | 1;
}

uint32_t g_indirect_draws = 0;
uint32_t g_coordinate_draws = 0;
std::atomic<uint32_t> g_skipped_presents{0};
#ifdef _WIN32
using ThreadClock = HANDLE;

ThreadClock current_thread_clock() {
    HANDLE thread = nullptr;
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &thread, THREAD_QUERY_LIMITED_INFORMATION, FALSE, 0);
    return thread;
}

double thread_seconds(ThreadClock thread) {
    FILETIME created, exited, kernel, user;
    if (!thread || !GetThreadTimes(thread, &created, &exited, &kernel, &user)) {
        return 0.0;
    }
    auto ticks = [](const FILETIME& time) { return (static_cast<uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime; };
    return static_cast<double>(ticks(kernel) + ticks(user)) * 1e-7;
}
#elif defined(__APPLE__)
using ThreadClock = thread_act_t;

ThreadClock current_thread_clock() {
    return mach_thread_self();
}

double thread_seconds(ThreadClock thread) {
    thread_basic_info_data_t info{};
    mach_msg_type_number_t count = THREAD_BASIC_INFO_COUNT;
    if (!thread || thread_info(thread, THREAD_BASIC_INFO, reinterpret_cast<thread_info_t>(&info), &count) != KERN_SUCCESS) {
        return 0.0;
    }
    return static_cast<double>(info.user_time.seconds + info.system_time.seconds) +
           static_cast<double>(info.user_time.microseconds + info.system_time.microseconds) * 1e-6;
}
#elif defined(WP_SWITCH_PERF_DIAGNOSTICS) || defined(__SWITCH2__)
using ThreadClock = Handle;

ThreadClock current_thread_clock() {
    return threadGetCurHandle();
}

double thread_seconds(ThreadClock thread) {
    u64 ticks = 0;
    Result rc = svcGetInfo(&ticks, InfoType_ThreadTickCount, thread, TickCountInfo_Total);
    if (R_FAILED(rc)) {
        rc = svcGetInfo(&ticks, InfoType_ThreadTickCountDeprecated, thread, TickCountInfo_Total);
    }
    if (R_FAILED(rc)) {
        static std::atomic_flag warned = ATOMIC_FLAG_INIT;
        if (!warned.test_and_set()) {
            log::write("profile", "thread CPU tick query unavailable: result=0x%x; CPU times will be unavailable", rc);
        }
        return std::numeric_limits<double>::quiet_NaN();
    }
    return static_cast<double>(ticks) / static_cast<double>(armGetSystemTickFreq());
}
#elif defined(__SWITCH__)
// libnx has no POSIX per-thread CPU clock. Leave this performance counter
// unavailable instead of reporting wall-clock time as CPU time.
using ThreadClock = int;

ThreadClock current_thread_clock() {
    return 0;
}

double thread_seconds(ThreadClock) {
    return 0.0;
}
#else
using ThreadClock = clockid_t;

ThreadClock current_thread_clock() {
    clockid_t clock = CLOCK_THREAD_CPUTIME_ID;
    pthread_getcpuclockid(pthread_self(), &clock);
    return clock;
}

double thread_seconds(ThreadClock clock) {
    timespec time{};
    if (clock_gettime(clock, &time) != 0) {
        return 0.0;
    }
    return static_cast<double>(time.tv_sec) + static_cast<double>(time.tv_nsec) * 1e-9;
}
#endif

std::atomic<bool> g_cpu_clock_known{false};
ThreadClock g_cpu_clock{};

void count_indirect(uint32_t draws) {
    uint32_t stages = ((g_bp[0x00] >> 10) & 15) + 1;
    bool indirect = false;
    bool coordinates = false;
    for (uint32_t i = 0; i < stages; i++) {
        uint32_t stage = g_bp[0x10 + i];
        indirect |= (stage & (3u << 7)) != 0 || (stage & (3u << 9)) != 0;
        coordinates |= (stage & ((63u << 13) | (1u << 20))) != 0;
    }
    g_indirect_draws += indirect ? draws : 0;
    g_coordinate_draws += coordinates && !indirect ? draws : 0;
}

void emit_unculled(DrawOutput& out, const ScreenVertex& a, const ScreenVertex& b, const ScreenVertex& c) {
    out.triangles.push_back(a);
    out.triangles.push_back(b);
    out.triangles.push_back(c);
    if (g_recording) {
        out.source_of.insert(out.source_of.end(), 3, render::kNoSource);
    }
}

ScreenVertex shifted(const ScreenVertex& vertex, float dx, float dy) {
    ScreenVertex result = vertex;
    result.x += dx * vertex.w;
    result.y += dy * vertex.w;
    return result;
}

void emit_line(DrawOutput& out, const Prepared& a, const Prepared& b) {
    if (!a.valid || !b.valid || a.vertex.w <= 0.0f || b.vertex.w <= 0.0f) {
        return;
    }
    float width = static_cast<float>(g_bp[0x22] & 0xFF) / 6.0f;
    float sx = b.vertex.x / b.vertex.w - a.vertex.x / a.vertex.w;
    float sy = b.vertex.y / b.vertex.w - a.vertex.y / a.vertex.w;
    float dx = std::fabs(sx) * g_canvas_width;
    float dy = std::fabs(sy) * g_canvas_height;
    float ox = 0.0f;
    float oy = 0.0f;
    if (dy > dx) {
        ox = width / g_canvas_width;
    } else {
        oy = width / g_canvas_height;
    }
    ScreenVertex a0 = shifted(a.vertex, -ox, -oy);
    ScreenVertex a1 = shifted(a.vertex, ox, oy);
    ScreenVertex b0 = shifted(b.vertex, -ox, -oy);
    ScreenVertex b1 = shifted(b.vertex, ox, oy);
    LinePointOffsets offsets = line_point_offsets(g_bp);
    if (offsets.line_coordinates != 0) {
        bool negative = line_offset_negative_side(sx, sy, dy > dx);
        offset_texture_coordinates(negative ? a0 : a1, offsets.line_coordinates, offsets.line, 0.0f);
        offset_texture_coordinates(negative ? b0 : b1, offsets.line_coordinates, offsets.line, 0.0f);
    }
    emit_unculled(out, a0, a1, b1);
    emit_unculled(out, a0, b1, b0);
}

void emit_point(DrawOutput& out, const Prepared& a) {
    if (!a.valid || a.vertex.w <= 0.0f) {
        return;
    }
    float size = static_cast<float>((g_bp[0x22] >> 8) & 0xFF) / 6.0f;
    float ox = size / g_canvas_width;
    float oy = size / g_canvas_height;
    ScreenVertex v0 = shifted(a.vertex, -ox, -oy);
    ScreenVertex v1 = shifted(a.vertex, ox, -oy);
    ScreenVertex v2 = shifted(a.vertex, ox, oy);
    ScreenVertex v3 = shifted(a.vertex, -ox, oy);
    LinePointOffsets offsets = line_point_offsets(g_bp);
    if (offsets.point_coordinates != 0) {
        offset_texture_coordinates(v0, offsets.point_coordinates, 0.0f, offsets.point);
        offset_texture_coordinates(v1, offsets.point_coordinates, offsets.point, offsets.point);
        offset_texture_coordinates(v2, offsets.point_coordinates, offsets.point, 0.0f);
    }
    emit_unculled(out, v0, v1, v2);
    emit_unculled(out, v0, v2, v3);
}

void capture_registers() {
    int written = 0;
    auto field = [&](const char* format, uint32_t index, uint32_t value) {
        std::fprintf(g_capture, format, index, value);
        if (++written % 8 == 0) {
            std::fputc(10, g_capture);
        }
    };
    for (uint32_t i = 0; i < 256; i++) {
        if (g_capture_first || g_bp[i] != g_captured_bp[i]) {
            field(" bp%02x=%06x", i, g_bp[i]);
            g_captured_bp[i] = g_bp[i];
        }
    }
    for (uint32_t i = 0; i < 8; i++) {
        if (g_capture_first || g_konst[i] != g_captured_konst[i]) {
            field(" konst%u=%06x", i, g_konst[i]);
            g_captured_konst[i] = g_konst[i];
        }
    }
    for (uint32_t i = 0; i < kXfSize; i++) {
        if ((g_capture_first && g_xf[i] != 0) || g_xf[i] != g_captured_xf[i]) {
            field(" xf%04x=%08x", i, g_xf[i]);
            g_captured_xf[i] = g_xf[i];
        }
    }
    g_capture_first = false;
    std::fputc(10, g_capture);
}

void capture_draw(uint8_t command, uint32_t count, size_t triangles, const Layout& layout, const Vertex* raw, const std::vector<Prepared>& vertices) {
    uint32_t vat = command & 7;
    std::fprintf(g_capture, "draw %d primitive=%u vat=%u vertices=%u triangles=%zu vcd=%08x %08x vat=%08x %08x %08x size=%u\n", g_capture_draws++,
                 (command >> 3) & 7, vat, count, triangles, g_vcd_low, g_vcd_high, g_vat[0][vat], g_vat[1][vat], g_vat[2][vat], layout.size);
    std::fprintf(g_capture, " arrays");
    for (uint32_t i = 0; i < kArrayCount; i++) {
        if (g_array_base[i] != 0) {
            std::fprintf(g_capture, " %u=%08x/%u", i, g_array_base[i], g_array_stride[i]);
        }
    }
    std::fputc(10, g_capture);
    capture_registers();
    uint32_t texgens = g_bp[0x00] & 15;
    for (uint32_t i = 0; i < count && i < 3; i++) {
        const Vertex& v = raw[i];
        const ScreenVertex& s = vertices[i].vertex;
        std::fprintf(g_capture, "  v%u pos=(%g %g %g) normal=(%g %g %g) pnmtx=%u screen=(%g %g %g %g)%s", i, v.position[0], v.position[1], v.position[2], v.normal[0],
                     v.normal[1], v.normal[2], v.position_matrix, s.x, s.y, s.z, s.w, vertices[i].valid ? "" : " invalid");
        for (uint32_t t = 0; t < kTexCoordCount; t++) {
            if (layout.texture[t].mode != 0) {
                std::fprintf(g_capture, " tex%u=(%g %g)", t, v.texture[t][0], v.texture[t][1]);
            }
        }
        for (uint32_t t = 0; t < texgens && t < kTexCoordCount; t++) {
            std::fprintf(g_capture, " uv%u=(%g %g %g) mtx%u=%u", t, s.uv[t][0], s.uv[t][1], s.uv[t][2], t, v.texture_matrix[t]);
        }
        std::fputc(10, g_capture);
    }
}

struct DrawJob {
    const uint8_t* data;
    const Layout* layout;
    uint32_t count;
    uint8_t command;
    bool in_list;
};

void build_draw(const DrawJob& job, std::vector<Prepared>& vertices, DrawOutput& out) {
    const Layout& layout = *job.layout;
    const uint8_t command = job.command;
    const uint8_t* data = job.data;
    const uint32_t count = job.count;
    vertices.resize(count);
    const uint8_t* stream = data;
    Vertex raw[3];
    Vertex vertex;
    begin_vertex(vertex);
    for (uint32_t i = 0; i < count; i++) {
        decode_vertex(layout, stream, vertex);
        if (i < 3) {
            raw[i] = vertex;
        }
        prepare(vertex, vertices[i]);
    }
    std::vector<ScreenVertex>& triangles = out.triangles;
    triangles.clear();
    out.prepared = vertices.data();
    out.source_of.clear();
    uint32_t primitive = (command >> 3) & 7;
    switch (primitive) {
    case 0:
    case 1:
        for (uint32_t i = 0; i + 3 < count; i += 4) {
            emit_triangle(out, vertices[i], vertices[i + 1], vertices[i + 2]);
            emit_triangle(out, vertices[i], vertices[i + 2], vertices[i + 3]);
        }
        break;
    case 2:
        for (uint32_t i = 0; i + 2 < count; i += 3) {
            emit_triangle(out, vertices[i], vertices[i + 1], vertices[i + 2]);
        }
        break;
    case 3:
        for (uint32_t i = 0; i + 2 < count; i++) {
            if (i & 1) {
                emit_triangle(out, vertices[i + 1], vertices[i], vertices[i + 2]);
            } else {
                emit_triangle(out, vertices[i], vertices[i + 1], vertices[i + 2]);
            }
        }
        break;
    case 4:
        for (uint32_t i = 1; i + 1 < count; i++) {
            emit_triangle(out, vertices[0], vertices[i], vertices[i + 1]);
        }
        break;
    case 5:
        for (uint32_t i = 0; i + 1 < count; i += 2) {
            emit_line(out, vertices[i], vertices[i + 1]);
        }
        break;
    case 6:
        for (uint32_t i = 0; i + 1 < count; i++) {
            emit_line(out, vertices[i], vertices[i + 1]);
        }
        break;
    default:
        for (uint32_t i = 0; i < count; i++) {
            emit_point(out, vertices[i]);
        }
        break;
    }
    if (g_log_draws && g_copy_total >= g_log_from && g_logged_prepared < 4000) {
        g_logged_prepared++;
        uint32_t image0 = g_bp[0x88];
        const ScreenVertex& v0 = vertices[0].vertex;
        std::fprintf(stderr, "P copy=%d cmd=%02x n=%u tri=%zu stg=%u tg=%u cull=%u blend=%06x z=%06x map0=%u/%ux%u v0=(%.2f %.2f %.2f)%s tev0=%06x/%06x\n",
                     g_copy_total, command, count, triangles.size() / 3, ((g_bp[0x00] >> 10) & 15) + 1, g_bp[0x00] & 15, (g_bp[0x00] >> 14) & 3,
                     g_bp[0x41], g_bp[0x40], (image0 >> 20) & 15, (image0 & 0x3FF) + 1, ((image0 >> 10) & 0x3FF) + 1, v0.x, v0.y, v0.z,
                     vertices[0].valid ? "" : " INVALID", g_bp[0xC0], g_bp[0xC1]);
        std::fprintf(stderr, "  regs=%06x %06x %06x %06x %06x %06x %06x %06x konst=%06x %06x %06x %06x order=%06x ksel=%06x c0=(%.2f %.2f %.2f %.2f) mat=%08x ctl=%08x\n",
                     g_bp[0xE0], g_bp[0xE1], g_bp[0xE2], g_bp[0xE3], g_bp[0xE4], g_bp[0xE5], g_bp[0xE6], g_bp[0xE7], g_konst[0], g_konst[1], g_konst[2],
                     g_konst[3], g_bp[0x28], g_bp[0xF6], vertices[0].vertex.color[0][0], vertices[0].vertex.color[0][1], vertices[0].vertex.color[0][2],
                     vertices[0].vertex.color[0][3], g_xf[0x100C], g_xf[0x100E]);
    }
    if (g_capture) {
        capture_draw(command, count, triangles.size() / 3, layout, raw, vertices);
    }
    out.recorded = g_recording && count <= render::kNoSource;
    if (out.recorded) {
        std::vector<std::array<float, 4>>& positions = out.positions;
        positions.resize(count);
        for (uint32_t i = 0; i < count; i++) {
            const ScreenVertex& v = vertices[i].vertex;
            positions[i] = {vertices[i].valid ? v.x : NAN, v.y, v.z, v.w};
        }
        render::DrawSource source;
        source.key = primitive < 5 ? draw_key(command, count, layout, data) : 0;
        if (source.key != 0) {
            bool indexed = layout.position.mode == kIndex8 || layout.position.mode == kIndex16;
            if (indexed || job.in_list) {
                uint64_t origin = indexed ? g_array_base[0] : reinterpret_cast<uintptr_t>(data);
                source.exact = ((source.key ^ origin) * 0xFF51AFD7ED558CCDull) | 1;
            }
        }
        for (uint32_t reg = 0x101A; reg <= 0x1026; reg++) {
            source.camera = (source.camera ^ g_xf[reg]) * 0x9E3779B1u;
        }
        source.positions = reinterpret_cast<const float(*)[4]>(positions.data());
        source.count = count;
        source.source_of = out.source_of.data();
        out.source = source;
    }
}

void submit_draw(const DrawOutput& out) {
    render::draw(out.triangles.data(), static_cast<uint32_t>(out.triangles.size()), out.recorded ? &out.source : nullptr);
}

constexpr uint32_t kRunLimit = 512;
constexpr uint32_t kShapeLimit = 4096; // Draws in a list that is drawn as one.
constexpr uint32_t kParallelRun = 16;
constexpr uint32_t kRunChunk = 4;
constexpr uint32_t kRunHelpers = 3;
#ifdef __ANDROID__
constexpr uint32_t kIdleSpins = 64;
#else
constexpr uint32_t kIdleSpins = 4000;
#endif

struct RunPool {
    std::atomic<uint64_t> state{0};
    std::atomic<uint32_t> done{0};
    std::atomic<uint32_t> sleepers{0};
    std::mutex mutex;
    std::condition_variable wake;
    uint32_t generation = 0;
};

std::vector<DrawJob> g_run;
std::vector<DrawOutput> g_outputs(kRunLimit + 1);
std::vector<Prepared> g_scratch[kRunHelpers + 1];
RunPool g_pool;

void relax() {
#if defined(__x86_64__) || defined(__i386__)
    __builtin_ia32_pause();
#elif defined(__aarch64__)
    asm volatile("yield");
#else
    std::this_thread::yield();
#endif
}

bool run_waiting() {
    uint64_t state = g_pool.state.load();
    return (state & 0xFFFF) < ((state >> 16) & 0xFFFF);
}

struct RunFormat {
    uint32_t stride;
    uint32_t inputs;
    bool normal;
    bool indices;
    bool lit;
};

struct RunPlace {
    uint32_t vertex;
    uint32_t index;
};

RunFormat g_format;
RunPlace g_places[kShapeLimit];
uint32_t g_pool_first = 0;
uint8_t* g_run_vertices = nullptr;
uint16_t* g_run_indices = nullptr;
float g_run_rows[render::kRunMaxRows][4];
uint64_t g_palette_serial = 1;
bool g_pool_packs = false;
uint32_t g_channels_read = 3;
VertexPlan g_plans[8]; // One for each vertex format of the run,
bool g_planned[8];     // if it can be unpacked that way.

uint32_t index_count(const DrawJob& job) {
    switch ((job.command >> 3) & 7) {
    case 0:
    case 1:
        return job.count / 4 * 6;
    case 2:
        return job.count / 3 * 3;
    default:
        return job.count >= 3 ? (job.count - 2) * 3 : 0;
    }
}

/// The color channels that a pixel can show. The game leaves values of other models in the registers of the others.
uint32_t channels_read() {
    const uint32_t stages = ((g_bp[0x00] >> 10) & 15) + 1;
    uint32_t read = 0;
    for (uint32_t i = 0; i < stages; i++) {
        const uint32_t channel = (g_bp[0x28 + i / 2] >> (i % 2 != 0 ? 19 : 7)) & 7;
        read |= channel < 2 ? 1u << channel : 0;
    }
    return read;
}

/// Decides how the draws from `first` to `end` of g_run are unpacked.
void plan_run(uint32_t first, uint32_t end) {
    VertexWants wants;
    wants.stride = g_format.stride;
    wants.inputs = g_format.inputs;
    wants.normal = g_format.normal;
    wants.indices = g_format.indices;
    for (uint32_t k = 0; k < 2; k++) {
        if (g_channels_read & (1u << k)) {
            // The shader wants the colors as they are and does the rest itself if there are lights.
            const uint8_t color = g_format.lit || g_colors.from_vertex[k][0] ? 0xFF : 0;
            const uint8_t alpha = g_format.lit || g_colors.from_vertex[k][1] ? 0xFF : 0;
            const uint8_t mask[4] = {color, color, color, alpha};
            std::memcpy(&wants.from_vertex[k], mask, sizeof mask);
            std::memcpy(wants.material[k], g_colors.material[k], sizeof wants.material[k]);
        }
    }
    wants.position_matrix = g_xf[0x1018] & 0x3F;
    std::memcpy(wants.texture_matrix, g_default_texture_matrix, sizeof wants.texture_matrix);
    uint32_t done = 0;
    for (uint32_t i = first; i < end; i++) {
        const uint32_t format = g_run[i].command & 7;
        if (!(done & (1u << format))) {
            done |= 1u << format;
            g_planned[format] = (!g_colors.lit || g_format.lit) && plan_vertices(g_plans[format], *g_run[i].layout, g_arrays, wants);
        }
    }
}

/// One vertex after the other, for whatever plan_run has no plan for.
void pack_vertices(const DrawJob& job, uint8_t* out) {
    const Layout& layout = *job.layout;
    const RunFormat format = g_format;
    const uint8_t* stream = job.data;
    Vertex vertex;
    begin_vertex(vertex);
    for (uint32_t i = 0; i < job.count; i++, out += format.stride) {
        decode_vertex(layout, stream, vertex);
        std::memcpy(out, vertex.position, 12);
        uint8_t colors[2][4];
        if (format.lit) {
            std::memcpy(colors, vertex.color, sizeof colors);
        } else {
            float eye[3] = {};
            if (g_colors.lit) {
                transform_position(vertex, eye);
            }
            color_bytes(vertex, eye, colors);
        }
        for (uint32_t k = 0; k < 2; k++) {
            if (!(g_channels_read & (1u << k))) {
                std::memset(colors[k], 0, sizeof colors[k]);
            }
        }
        std::memcpy(out + 12, colors, 8);
        uint8_t* p = out + 20;
        if (format.normal) {
            std::memcpy(p, vertex.normal, 12);
            p += 12;
        }
        if (format.indices) {
            p[0] = static_cast<uint8_t>(vertex.position_matrix);
            for (uint32_t k = 0; k < kTexCoordCount; k++) {
                p[1 + k] = static_cast<uint8_t>(vertex.texture_matrix[k]);
            }
            p[9] = p[10] = p[11] = 0;
            p += 12;
        }
        std::memcpy(p, vertex.texture, format.inputs * sizeof(float[2]));
    }
}

void pack_draw(uint32_t at) {
    const DrawJob& job = g_run[at];
    const uint32_t count = job.count;
    const uint32_t first = g_places[at].vertex;
    uint8_t* out = g_run_vertices + static_cast<size_t>(first) * g_format.stride;
    if (g_planned[job.command & 7]) {
        unpack_vertices(g_plans[job.command & 7], job.data, out, count);
    } else {
        pack_vertices(job, out);
    }
    uint16_t* index = g_run_indices + g_places[at].index;
    auto triangle = [&index, first](uint32_t a, uint32_t b, uint32_t c) {
        index[0] = static_cast<uint16_t>(first + a);
        index[1] = static_cast<uint16_t>(first + b);
        index[2] = static_cast<uint16_t>(first + c);
        index += 3;
    };
    switch ((job.command >> 3) & 7) {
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
}

bool build_some(uint32_t thread) {
    uint64_t state = g_pool.state.load();
    uint32_t index = state & 0xFFFF;
    uint32_t count = (state >> 16) & 0xFFFF;
    if (index >= count) {
        return false;
    }
    if (!g_pool.state.compare_exchange_strong(state, state + kRunChunk)) {
        return true;
    }
    uint32_t end = std::min(count, index + kRunChunk);
    for (uint32_t i = index; i < end; i++) {
        if (g_pool_packs) {
            pack_draw(g_pool_first + i);
        } else {
            build_draw(g_run[i], g_scratch[thread], g_outputs[i]);
        }
    }
    g_pool.done.fetch_add(end - index);
    return true;
}

void run_helper(uint32_t thread) {
    uint32_t idle = 0;
    for (;;) {
        if (build_some(thread)) {
            idle = 0;
        } else if (++idle < kIdleSpins) {
            relax();
        } else {
            std::unique_lock<std::mutex> lock(g_pool.mutex);
            g_pool.sleepers++;
            g_pool.wake.wait(lock, run_waiting);
            g_pool.sleepers--;
            idle = 0;
        }
    }
}

uint32_t start_helpers() {
    uint32_t cores = std::thread::hardware_concurrency();
    uint32_t helpers = cores > 4 && std::getenv("WP_SERIAL_DRAWS") == nullptr ? std::min(kRunHelpers, cores - 3) : 0;
    for (uint32_t i = 0; i < helpers; i++) {
        std::thread(run_helper, i + 1).detach();
    }
    return helpers;
}

void build_run(uint32_t count) {
    g_pool.done = 0;
    g_pool.state = (static_cast<uint64_t>(++g_pool.generation) << 32) | (static_cast<uint64_t>(count) << 16);
    if (g_pool.sleepers.load() != 0) {
        g_pool.mutex.lock();
        g_pool.mutex.unlock();
        g_pool.wake.notify_all();
    }
    while (build_some(0)) {
    }
    while (g_pool.done.load() != count) {
        relax();
    }
}

void check_draw(uint32_t index) {
    static uint32_t checked = 0;
    static uint32_t different = 0;
    const DrawOutput& built = g_outputs[index];
    DrawOutput& again = g_outputs[kRunLimit];
    build_draw(g_run[index], g_scratch[0], again);
    bool same = built.recorded == again.recorded && built.triangles.size() == again.triangles.size() && built.source_of == again.source_of &&
                std::memcmp(built.triangles.data(), again.triangles.data(), built.triangles.size() * sizeof(ScreenVertex)) == 0;
    if (same && built.recorded) {
        same = built.source.key == again.source.key && built.source.exact == again.source.exact && built.source.camera == again.source.camera &&
               built.source.count == again.source.count &&
               std::memcmp(built.positions.data(), again.positions.data(), built.source.count * sizeof(float[4])) == 0;
    }
    different += !same;
    if ((++checked & 0xFFFFF) == 0) {
        log::write("draws", "%u draws built on helper threads checked, %u differ", checked, different);
    }
}

void copy_rows(float (*to)[4], uint32_t address) {
    std::memcpy(to, &g_xf[address], sizeof(float[3][4]));
}

uint32_t begin_packed_run() {
    const TexGenState& texgen = g_texgen;
    const ProjectionState& p = g_projection;
    RunFormat format{};
    for (uint32_t i = 0; i < texgen.count; i++) {
        uint32_t source = texgen.unit[i].source;
        format.normal |= source == 1;
        if (source >= 5 && source < 13) {
            format.inputs = std::max(format.inputs, source - 4);
        }
    }
    format.indices = (g_vcd_low & 0x1FF) != 0;
    static const bool processor_lights = std::getenv("WP_CPU_LIGHTS") != nullptr;
    format.lit = g_colors.lit && !processor_lights;
    format.normal |= format.lit;
    format.stride = 20 + (format.normal ? 12 : 0) + (format.indices ? 12 : 0) + format.inputs * 8;
    g_format = format;
    uint32_t rows = render::kRunHeaderRows + render::kRunUnitRows * texgen.count;
    g_channels_read = channels_read();
    std::memset(g_run_rows, 0, sizeof(float[4]) * rows);
    float header[4][4] = {{p.a, p.b, p.c, p.d},
                          {p.e, p.f, p.orthographic ? 1.0f : 0.0f, format.indices ? 0.0f : 4.0f},
                          {p.x_scale, p.x_offset, p.y_scale, p.y_offset},
                          {p.z_scale, kDepthRange - p.z_offset, 0.0f, static_cast<float>(texgen.count + (texgen.dual ? 16 : 0))}};
    std::memcpy(g_run_rows, header, sizeof header);
    if (!format.indices) {
        copy_rows(g_run_rows + 4, (g_xf[0x1018] & 0x3F) * 4);
    }
    for (uint32_t i = 0; i < texgen.count; i++) {
        const TexGenUnit& unit = texgen.unit[i];
        uint32_t at = render::kRunHeaderRows + render::kRunUnitRows * i;
        g_run_rows[at][0] = static_cast<float>(unit.source);
        g_run_rows[at][1] = static_cast<float>((unit.projected ? 1 : 0) | (unit.abc1 ? 2 : 0) | (((unit.post >> 8) & 1) ? 4 : 0));
        g_run_rows[at][2] = format.indices ? 0.0f : static_cast<float>(at + 1);
        if (!format.indices) {
            copy_rows(g_run_rows + at + 1, g_default_texture_matrix[i] * 4);
        }
        copy_rows(g_run_rows + at + 4, 0x500 + (unit.post & 0x3F) * 4);
    }
    if (format.lit) {
        float (*light)[4] = g_run_rows + rows;
        std::memset(light, 0, sizeof(float[4]) * render::kRunLightRows);
        g_run_rows[3][3] += 32.0f;
        uint32_t used = 0;
        for (uint32_t k = 0; k < 2; k++) {
            uint32_t color = g_xf[0x100E + k] & 0x7FFF;
            uint32_t alpha = g_xf[0x1010 + k] & 0x7FFF;
            light[0][k] = static_cast<float>(color);
            light[0][2 + k] = static_cast<float>(alpha);
            used |= (color & 2) ? ((color >> 2) & 15) | (((color >> 11) & 15) << 4) : 0;
            used |= (alpha & 2) ? ((alpha >> 2) & 15) | (((alpha >> 11) & 15) << 4) : 0;
            for (uint32_t i = 0; i < 4; i++) {
                light[1 + k][i] = static_cast<float>((g_xf[0x100C + k] >> (24 - 8 * i)) & 0xFF);
                light[3 + k][i] = static_cast<float>((g_xf[0x100A + k] >> (24 - 8 * i)) & 0xFF);
            }
        }
        if (!format.indices) {
            copy_rows(light + 5, render::kNormalWords + (g_xf[0x1018] & 31) * 3);
        }
        for (uint32_t n = 0; n < 8; n++) {
            if (used & (1u << n)) {
                uint32_t base = 0x600 + n * 16;
                for (uint32_t i = 0; i < 4; i++) {
                    light[8 + n * 4][i] = static_cast<float>((g_xf[base + 3] >> (24 - 8 * i)) & 0xFF);
                }
                copy_rows(light + 9 + n * 4, base + 4);
            }
        }
        rows += render::kRunLightRows;
    }
    return rows;
}

constexpr uint32_t kKeptMinVertices = 32;
constexpr uint32_t kKeptCheckBytes = 64;
constexpr uint32_t kKeptChanges = 4;
constexpr uint64_t kKeptSleepFrames = 64;
constexpr size_t kKeptLimit = 1u << 15;
constexpr uint32_t kKeptArrays = 12;
constexpr uint32_t kUnannounced = 2;
constexpr uint32_t kKeptVersions = 4;
constexpr uint64_t kKeptIdleFrames = 8; // The graphics chip is never that many pictures behind.

struct KeptRange {
    uint32_t first;
    uint32_t last;
    uint32_t size;
};

/// A list as it was unpacked once. The game goes back and forth between a few looks of a model, hence several for each list.
struct KeptVersion {
    uint64_t content = 0;
    uint64_t drawn = 0;
    bool stored = false;
    bool placed = false;
    render::KeptRun kept;
};

struct KeptList {
    uint64_t wake = 0;
    uint64_t memory = 0;  // Hash of everything the list reads from memory,
    uint64_t written = 0; // and the state of that memory at the time.
    uint32_t unannounced = 0; // How often something had written to it without a word.
    uint32_t arrays = 0;
    uint32_t latest = 0; // Of the versions.
    bool compared = false;
    bool scanned = false;
    bool lacks_color[2] = {};
    KeptVersion versions[kKeptVersions];
    KeptRange ranges[kKeptArrays] = {};
    uint64_t spans = 0;
    uint64_t seen[kKeptVersions] = {}; // What it was the last times it had to be unpacked.
    uint32_t next_seen = 0;
    uint32_t changes = 0;
    uint64_t unpacked_memory = 0;
};

/// Why a run had to be unpacked, for the log.
enum Unpacked : uint32_t { kFewVertices, kNotInList, kAsleep, kFarApart, kNewList, kNewMemory, kNewLook, kSecondTime, kUnpackedReasons };
constexpr const char* kUnpackedNames[kUnpackedReasons] = {"few vertices", "not in a list", "asleep", "far apart", "new", "other memory", "other look", "second time"};
uint32_t g_unpacked_runs[kUnpackedReasons] = {};
uint32_t g_unpacked_vertices[kUnpackedReasons] = {};

std::unordered_map<uint64_t, KeptList> g_kept;
uint32_t g_kept_generation = 1; // Another one whenever g_kept has been emptied.
std::unordered_map<const KeptVersion*, std::vector<uint8_t>> g_kept_copies; // Only for WP_CHECK_KEPT.
uint64_t g_kept_frame = 0;
uint32_t g_kept_drawn = 0;
uint32_t g_kept_decoded = 0;
uint32_t g_kept_stored = 0;
uint64_t g_kept_checked = 0;
uint32_t g_kept_held = 0;
bool g_kept_refused = false;
uint32_t g_kept_verified = 0;
uint32_t g_kept_different = 0;

uint64_t mix(uint64_t hash, uint64_t value) {
    hash = (hash ^ value) * 1099511628211ull;
    return hash ^ (hash >> 29);
}

KeptVersion* stored_version(KeptList& list, uint64_t content) {
    for (uint32_t i = 0; i < kKeptVersions; i++) {
        const uint32_t at = (list.latest + i) % kKeptVersions;
        if (list.versions[at].stored && list.versions[at].content == content) {
            list.latest = at;
            return &list.versions[at];
        }
    }
    return nullptr;
}

/// A free place for another version, or that of the one that has not been drawn for the longest time.
KeptVersion& oldest_version(KeptList& list) {
    uint32_t oldest = 0;
    for (uint32_t i = 0; i < kKeptVersions; i++) {
        if (!list.versions[i].stored) {
            oldest = i;
            break;
        }
        if (list.versions[i].drawn < list.versions[oldest].drawn) {
            oldest = i;
        }
    }
    list.latest = oldest;
    return list.versions[oldest];
}

/// What a kept list is made for besides its draws: the layout of its vertices and that of the finished ones.
struct KeptFormat {
    uint64_t formats;
    uint64_t descriptions;
    uint32_t finished;

    bool operator==(const KeptFormat&) const = default;
};

KeptFormat kept_format() {
    static uint64_t formats = 0;
    static uint64_t serial = 0;
    if (serial != g_format_serial) {
        serial = g_format_serial;
        formats = render::hash_bytes(reinterpret_cast<const uint8_t*>(g_vat), sizeof g_vat);
    }
    return {formats, g_vcd_low | (static_cast<uint64_t>(g_vcd_high) << 32),
            g_format.stride | (g_format.inputs << 8) | (g_format.normal ? 1u << 16 : 0) | (g_format.indices ? 1u << 17 : 0) | (g_format.lit ? 1u << 18 : 0)};
}

bool worth_keeping(uint32_t vertices) {
    return vertices >= kKeptMinVertices && (!g_colors.lit || g_format.lit);
}

/// Stays where it is until forget_kept().
KeptList& kept_list(const KeptFormat& format, const uint8_t* first, const uint8_t* last, uint32_t draws, uint32_t vertices, uint32_t indices) {
    const uint64_t words[8] = {static_cast<uint64_t>(reinterpret_cast<uintptr_t>(first)),
                               static_cast<uint64_t>(reinterpret_cast<uintptr_t>(last)),
                               draws,
                               vertices,
                               indices,
                               format.finished,
                               format.descriptions,
                               format.formats};
    return g_kept[render::hash_bytes(reinterpret_cast<const uint8_t*>(words), sizeof words)];
}

KeptList* kept_for(const uint8_t* first, const uint8_t* last, uint32_t draws, uint32_t vertices, uint32_t indices) {
    if (!worth_keeping(vertices)) {
        return nullptr;
    }
    KeptList& list = kept_list(kept_format(), first, last, draws, vertices, indices);
    return g_kept_frame < list.wake ? nullptr : &list;
}

KeptList* find_kept(uint32_t first, uint32_t end, uint32_t vertices, uint32_t indices) {
    for (uint32_t i = first; i < end; i++) {
        if (!g_run[i].in_list) {
            return nullptr;
        }
    }
    return kept_for(g_run[first].data, g_run[end - 1].data, end - first, vertices, indices);
}

template <typename Visit>
void visit_spans(uint32_t first, uint32_t end, Visit visit) {
    const uint8_t* begin = g_run[first].data - 3;
    const uint8_t* stop = begin;
    for (uint32_t i = first; i < end; i++) {
        const DrawJob& job = g_run[i];
        if (job.data - 3 != stop) {
            visit(begin, static_cast<size_t>(stop - begin));
            begin = job.data - 3;
        }
        stop = job.data + static_cast<size_t>(job.count) * job.layout->size;
    }
    visit(begin, static_cast<size_t>(stop - begin));
}

uint64_t hash_spans(uint32_t first, uint32_t end) {
    uint64_t hash = 0;
    visit_spans(first, end, [&](const uint8_t* data, size_t size) {
        g_kept_checked += size;
        hash = mix(hash, render::hash_bytes(data, size));
    });
    return hash;
}

uint64_t written_spans(uint32_t first, uint32_t end) {
    uint64_t state = 0;
    visit_spans(first, end, [&](const uint8_t* data, size_t size) { state = mix(state, written::state(data, size)); });
    return state;
}

void scan_ranges(KeptList& list, uint32_t first, uint32_t end) {
    list.arrays = 0;
    list.lacks_color[0] = false;
    list.lacks_color[1] = false;
    for (KeptRange& range : list.ranges) {
        range = {~0u, 0, 0};
    }
    for (uint32_t i = first; i < end; i++) {
        const DrawJob& job = g_run[i];
        const Layout& layout = *job.layout;
        const Element* elements[kKeptArrays] = {&layout.position, &layout.normal, &layout.color[0], &layout.color[1]};
        for (uint32_t k = 0; k < kTexCoordCount; k++) {
            elements[4 + k] = &layout.texture[k];
        }
        list.lacks_color[0] |= layout.color[0].mode == kNone;
        list.lacks_color[1] |= layout.color[1].mode == kNone;
        uint32_t skip = (layout.position_matrix ? 1 : 0) + static_cast<uint32_t>(__builtin_popcount(layout.texture_matrices));
        uint32_t steps[kKeptArrays];
        uint32_t used = 0;
        for (uint32_t a = 0; a < kKeptArrays; a++) {
            const Element& element = *elements[a];
            steps[a] = element.mode == kDirect ? element.direct_size : (element.mode == kIndex8 ? 1 : (element.mode == kIndex16 ? 2 : 0));
            if (element.mode == kIndex8 || element.mode == kIndex16) {
                used |= 1u << a;
                list.ranges[a].size = std::max(list.ranges[a].size, element.direct_size);
            }
        }
        list.arrays |= used;
        const uint8_t* stream = job.data;
        for (uint32_t v = 0; v < job.count; v++) {
            stream += skip;
            for (uint32_t a = 0; a < kKeptArrays; a++) {
                if (used & (1u << a)) {
                    uint32_t index = steps[a] == 1 ? stream[0] : be16(stream);
                    KeptRange& range = list.ranges[a];
                    range.first = std::min(range.first, index);
                    range.last = std::max(range.last, index);
                }
                stream += steps[a];
            }
        }
    }
}

/// The parts of the vertex arrays a list reads. False when they are too large to look at for every picture.
template <typename Visit>
bool visit_arrays(const KeptList& list, uint32_t vertices, Visit visit) {
    size_t budget = static_cast<size_t>(vertices) * kKeptCheckBytes;
    for (uint32_t a = 0; a < kKeptArrays; a++) {
        const KeptRange& range = list.ranges[a];
        if (!(list.arrays & (1u << a)) || range.first > range.last) {
            continue;
        }
        const VertexArray& state = g_arrays[a];
        size_t offset = static_cast<size_t>(range.first) * state.stride;
        size_t bytes = static_cast<size_t>(range.last - range.first) * state.stride + range.size;
        if (bytes > budget || static_cast<size_t>(state.address & kAddressMask) + offset + bytes + kArrayReadMargin > kPhysicalSize) {
            return false;
        }
        budget -= bytes;
        visit((static_cast<uint64_t>(state.stride) << 32) | state.address, state.base + offset, bytes);
    }
    return true;
}

/// The state of all memory a list reads, given that of the list itself. The ranges have to be known.
bool kept_written(const KeptList& list, uint32_t vertices, uint64_t& state) {
    return visit_arrays(list, vertices, [&](uint64_t place, const uint8_t* data, size_t size) { state = mix(mix(state, place), written::state(data, size)); });
}

/// What a kept list depends on besides memory.
uint64_t kept_registers(const KeptList& list, uint64_t hash) {
    for (uint32_t k = 0; k < 2; k++) {
        if (!(g_channels_read & (1u << k))) {
            hash = mix(hash, 8);
            continue;
        }
        uint32_t controls = g_xf[0x100E + k] | g_xf[0x1010 + k];
        uint32_t sources = (g_colors.from_vertex[k][0] ? 1u : 0u) | (g_colors.from_vertex[k][1] ? 2u : 0u);
        bool material = g_format.lit ? list.lacks_color[k] && (controls & 0x41) != 0 : list.lacks_color[k] || sources != 3;
        hash = mix(hash, g_format.lit ? 4 : sources);
        hash = mix(hash, material ? (1ull << 32) | g_xf[0x100C + k] : 0);
    }
    if (g_format.indices) {
        hash = mix(hash, (static_cast<uint64_t>(g_xf[0x1019]) << 32) | g_xf[0x1018]);
    }
    return hash;
}

/// `whole` is the state of a display list that is drawn as one; without it the state is that of the draws.
bool kept_content(KeptList& list, uint32_t first, uint32_t end, uint32_t vertices, uint64_t& content, const uint8_t* whole = nullptr, size_t whole_size = 0) {
    const bool tracked = written::known() && list.unannounced < kUnannounced;
    auto state_of_draws = [&] { return whole ? written::state(whole, whole_size) : written_spans(first, end); };
    uint64_t spans_state = 0;
    bool same = false;
    if (tracked) {
        spans_state = state_of_draws();
        uint64_t state = spans_state;
        same = list.compared && kept_written(list, vertices, state) && state == list.written;
        if (same && !written::recheck(g_kept_frame, reinterpret_cast<uintptr_t>(g_run[first].data) >> 5)) {
            content = kept_registers(list, list.memory);
            return true;
        }
    }
    uint64_t hash = hash_spans(first, end);
    if (!list.scanned || list.spans != hash) {
        scan_ranges(list, first, end);
        list.spans = hash;
        list.scanned = true;
    }
    uint64_t state = spans_state;
    if (tracked && !kept_written(list, vertices, state)) {
        return false;
    }
    if (!visit_arrays(list, vertices, [&](uint64_t place, const uint8_t* data, size_t size) {
            g_kept_checked += size;
            hash = mix(mix(hash, place), render::hash_bytes(data, size));
        })) {
        return false;
    }
    if (same && hash != list.memory) {
        uint64_t now = state_of_draws();
        if (kept_written(list, vertices, now) && now == list.written) {
            written::missed("a model", kRamBase | static_cast<uint32_t>(g_run[first].data - g_memory));
            list.unannounced++;
        }
    }
    list.memory = hash;
    list.written = state;
    list.compared = tracked;
    content = kept_registers(list, hash);
    return true;
}

void forget_kept() {
    g_kept.clear();
    g_kept_copies.clear();
    g_kept_generation++;
    g_kept_held = 0;
    render::reset_kept();
}

bool keeps_models() {
    static const settings::LiveFlag keeps("video.keep_models", "WP_KEEP_MODELS");
    return keeps() && !g_kept_refused;
}

bool verifies_kept() {
    static const bool verify = std::getenv("WP_CHECK_KEPT") != nullptr;
    return verify;
}

render::VertexRun describe_run(uint32_t vertices, uint32_t indices, uint32_t rows, uint32_t cull) {
    render::VertexRun run;
    run.stride = g_format.stride;
    run.texture_inputs = g_format.inputs;
    run.normal = g_format.normal;
    run.matrix_indices = g_format.indices;
    run.cull = cull;
    run.vertices = vertices;
    run.indices = indices;
    run.rows = g_run_rows;
    run.row_count = rows;
    run.palette = g_format.indices ? g_xf : nullptr;
    run.palette_serial = g_palette_serial;
    return run;
}

uint32_t run_helpers() {
    static const uint32_t helpers = start_helpers();
    return helpers;
}

/// Draws the draws from `first` to `end` of g_run, whose places are known, with one call.
bool pack_part(uint32_t first, uint32_t end, uint32_t vertices, uint32_t indices, uint32_t rows, uint32_t cull, const uint8_t* whole = nullptr, size_t whole_size = 0) {
    const bool keeping = keeps_models();
    render::VertexRun run = describe_run(vertices, indices, rows, cull);
    if (g_recording) {
        uint64_t words[6] = {static_cast<uint64_t>(reinterpret_cast<uintptr_t>(g_run[first].data)),
                             end - first,
                             vertices,
                             indices,
                             g_format.stride | (static_cast<uint64_t>(rows) << 16) | (static_cast<uint64_t>(cull) << 32),
                             (static_cast<uint64_t>(g_bp[0x94]) << 32) | g_bp[0x88]};
        run.key = render::hash_bytes(reinterpret_cast<const uint8_t*>(words), sizeof words) | 1;
        run.shape = render::hash_bytes(reinterpret_cast<const uint8_t*>(words + 1), 4 * sizeof words[0]) | 1;
        for (uint32_t reg = 0x101A; reg <= 0x1026; reg++) {
            run.camera = (run.camera ^ g_xf[reg]) * 0x9E3779B1u;
        }
        run.matrix = g_xf[0x1018] & 0x3F;
    }
    KeptList* list = keeping ? find_kept(first, end, vertices, indices) : nullptr;
    uint64_t content = 0;
    Unpacked reason = vertices < kKeptMinVertices ? kFewVertices : g_run[first].in_list && g_run[end - 1].in_list ? kAsleep : kNotInList;
    if (list && !kept_content(*list, first, end, vertices, content, whole, whole_size)) {
        list->wake = g_kept_frame + kKeptSleepFrames;
        list = nullptr;
        reason = kFarApart;
    }
    const bool verify = verifies_kept();
    KeptVersion* const held = list ? stored_version(*list, content) : nullptr;
    if (held && !verify && render::draw_kept(run, held->kept)) {
        g_kept_drawn++;
        held->drawn = g_kept_frame;
        return true;
    }
    if (!render::begin_run(run, &g_run_vertices, &g_run_indices)) {
        return false;
    }
    plan_run(first, end);
    uint32_t jobs = end - first;
    if (jobs >= kParallelRun && run_helpers() != 0) {
        g_pool_packs = true;
        g_pool_first = first;
        build_run(jobs);
        g_pool_packs = false;
    } else {
        for (uint32_t i = first; i < end; i++) {
            pack_draw(i);
        }
    }
    const size_t vertex_bytes = static_cast<size_t>(vertices) * g_format.stride;
    const size_t index_bytes = static_cast<size_t>(indices) * sizeof(uint16_t);
    if (held && !verify) {
        held->stored = false;
    } else if (held) {
        g_kept_verified++;
        const std::vector<uint8_t>& copy = g_kept_copies[held];
        if (copy.size() != vertex_bytes + index_bytes || std::memcmp(copy.data(), g_run_vertices, vertex_bytes) != 0 ||
            std::memcmp(copy.data() + vertex_bytes, g_run_indices, index_bytes) != 0) {
            g_kept_different++;
        }
    } else if (list) {
        g_kept_decoded++;
        reason = list->unpacked_memory == 0 ? kNewList : list->unpacked_memory != list->memory ? kNewMemory : kNewLook;
        list->unpacked_memory = list->memory;
        uint64_t after = 0;
        uint64_t* const seen = std::find(list->seen, list->seen + kKeptVersions, content);
        if (seen != list->seen + kKeptVersions && kept_content(*list, first, end, vertices, after, whole, whole_size) && after == content) {
            reason = kSecondTime;
            *seen = 0;
            list->changes = 0;
            KeptVersion& version = oldest_version(*list);
            // What the graphics chip may still read is not written over: then the version gets a new place.
            const bool idle = version.drawn + kKeptIdleFrames < g_kept_frame;
            version.stored = render::keep_run(run, g_run_vertices, g_run_indices, version.kept, version.placed && idle);
            version.placed = version.stored;
            version.content = content;
            version.drawn = g_kept_frame;
            if (version.stored) {
                g_kept_stored++;
                g_kept_held++;
                if (verify) {
                    std::vector<uint8_t>& copy = g_kept_copies[&version];
                    copy.assign(g_run_vertices, g_run_vertices + vertex_bytes);
                    copy.insert(copy.end(), reinterpret_cast<const uint8_t*>(g_run_indices), reinterpret_cast<const uint8_t*>(g_run_indices) + index_bytes);
                }
            } else {
                g_kept_refused = g_kept_held == 0;
            }
            if (!version.stored || g_kept.size() > kKeptLimit) {
                forget_kept();
            }
        } else {
            if (++list->changes > kKeptChanges) {
                list->changes = kKeptChanges;
                list->wake = g_kept_frame + kKeptSleepFrames;
            }
            list->seen[list->next_seen] = content;
            list->next_seen = (list->next_seen + 1) % kKeptVersions;
        }
    }
    if (!held || !verify) {
        g_unpacked_runs[reason]++;
        g_unpacked_vertices[reason] += vertices;
    }
    return true;
}

void pack_run(uint32_t count) {
    uint32_t cull = (g_bp[0x00] >> 14) & 3;
    if (cull == 3) {
        return;
    }
    uint32_t rows = begin_packed_run();
    uint32_t first = 0;
    while (first < count) {
        uint32_t end = first;
        uint32_t vertices = 0;
        uint32_t indices = 0;
        while (end < count && vertices + g_run[end].count <= 0xFFFF) {
            g_places[end] = {vertices, indices};
            vertices += g_run[end].count;
            indices += index_count(g_run[end]);
            end++;
        }
        if (indices != 0 && !pack_part(first, end, vertices, indices, rows, cull)) {
            return;
        }
        first = end;
    }
}

bool run_of_triangles() {
    for (const DrawJob& job : g_run) {
        if (((job.command >> 3) & 7) >= 5) {
            return false;
        }
    }
    return true;
}

bool run_in_lists() {
    for (const DrawJob& job : g_run) {
        if (!job.in_list) {
            return false;
        }
    }
    return true;
}

bool covers_picture(float left, float top, float right, float bottom) {
    return left <= 1.0f && top <= 1.0f && right >= kEfbWidth - 1.0f && bottom >= kPictureHeight - 1.0f;
}

int canvas_kind(uint32_t count) {
    const ProjectionState& p = g_projection;
    float half_width = xf_float(0x101A);
    float half_height = xf_float(0x101B);
    float center_x = xf_float(0x101D) - kViewportOffset;
    float center_y = xf_float(0x101E) - kViewportOffset;
    if (!covers_picture(center_x - std::fabs(half_width), center_y - std::fabs(half_height), center_x + std::fabs(half_width), center_y + std::fabs(half_height))) {
        return render::kInPicture;
    }
    bool perspective = !p.orthographic;
    bool world = perspective && p.e != 0.0f && p.f / p.e > kWorldFar;
    bool layout = world && std::fabs(p.c - kLayoutScale) < 1e-3f;
    uint32_t largest = 0;
    uint32_t total = 0;
    for (uint32_t i = 0; i < count; i++) {
        largest = std::max(largest, g_run[i].count);
        total += g_run[i].count;
    }
    if (world && !layout && largest > kSmallDraw) {
        return render::kWorld;
    }
    int outside = world ? render::kWorld : render::kInPicture;
    if (total == 0 || total > kMeasuredVertices) {
        return outside;
    }
    float left = 1e9f;
    float top = 1e9f;
    float right = -1e9f;
    float bottom = -1e9f;
    float nearest = 1e9f;
    float farthest = -1e9f;
    Vertex vertex;
    for (uint32_t i = 0; i < count; i++) {
        const DrawJob& job = g_run[i];
        const uint8_t* stream = job.data;
        begin_vertex(vertex);
        for (uint32_t k = 0; k < job.count; k++) {
            decode_vertex(*job.layout, stream, vertex);
            float eye[3];
            transform_position(vertex, eye);
            nearest = std::min(nearest, eye[2]);
            farthest = std::max(farthest, eye[2]);
            float x;
            float y;
            if (perspective) {
                if (eye[2] >= 0.0f) {
                    return outside;
                }
                x = (p.a * eye[0] + p.b * eye[2]) / -eye[2];
                y = (p.c * eye[1] + p.d * eye[2]) / -eye[2];
            } else {
                x = p.a * eye[0] + p.b;
                y = p.c * eye[1] + p.d;
            }
            x = center_x + x * half_width;
            y = center_y + y * half_height;
            left = std::min(left, x);
            right = std::max(right, x);
            top = std::min(top, y);
            bottom = std::max(bottom, y);
        }
    }
    bool whole = covers_picture(left, top, right, bottom);
    int flat = whole ? render::kStretched : left <= 1.0f && right >= kEfbWidth - 1.0f ? render::kWide : render::kInPicture;
    if (layout && nearest > kLayoutNear && farthest < kLayoutFar) {
        return flat;
    }
    if (world && largest > kSmallDraw) {
        return render::kWorld;
    }
    if (world) {
        return whole && farthest - nearest <= -farthest * kFlatDepth ? render::kStretched : render::kWorld;
    }
    return flat;
}

bool screen_camera() {
    const ProjectionState& p = g_projection;
    if (p.orthographic || p.c == 0.0f || std::fabs(p.c - kLayoutScale) < 1e-3f) {
        return false;
    }
    float half_width = xf_float(0x101A);
    float half_height = xf_float(0x101B);
    float center_x = xf_float(0x101D) - kViewportOffset;
    float center_y = xf_float(0x101E) - kViewportOffset;
    if (!covers_picture(center_x - std::fabs(half_width), center_y - std::fabs(half_height), center_x + std::fabs(half_width), center_y + std::fabs(half_height))) {
        return false;
    }
    return std::fabs(p.a / p.c - kScreenAspect) < kScreenAspectSlack;
}

bool maps_canvas_copy() {
    uint32_t stages = ((g_bp[0x00] >> 10) & 15) + 1;
    for (uint32_t i = 0; i < stages; i++) {
        uint32_t order = g_bp[0x28 + i / 2] >> (i % 2 != 0 ? 12 : 0);
        if ((order & 0x40) == 0 || ((g_xf[0x1040 + ((order >> 3) & 7)] >> 7) & 31) != 0) {
            continue;
        }
        uint32_t map = order & 7;
        uint32_t image = g_bp[map < 4 ? 0x94 + map : 0xB4 + (map - 4)];
        if (render::canvas_copy(0x80000000u | ((image & 0x00FFFFFF) << 5))) {
            return true;
        }
    }
    return false;
}

void fit_canvas(uint32_t count) {
    render::Canvas canvas = render::canvas();
    g_canvas_width = kEfbWidth + 2.0f * canvas.margin_x;
    g_canvas_height = kEfbHeight + 2.0f * canvas.margin_y;
    if (canvas.margin_x == 0 && canvas.margin_y == 0) {
        render::set_canvas_kind(render::kInPicture);
        return;
    }
    int kind = canvas_kind(count);
    if ((kind == render::kStretched || kind == render::kWide) && !canvas.world) {
        kind = render::kInPicture;
    }
    if (kind == render::kInPicture && canvas.world && maps_canvas_copy()) {
        kind = render::kStretched;
    }
    if (kind == render::kInPicture && canvas.world && screen_camera()) {
        kind = render::kWorld;
    }
    bool right_edge = kind == render::kInPicture && g_right_anchor && canvas.world;
    render::set_canvas_kind(right_edge ? render::kRightEdge : kind);
    float scale_x = kEfbWidth / g_canvas_width;
    float scale_y = kEfbHeight / g_canvas_height;
    float offset_y = 0.0f;
    if (kind == render::kStretched) {
        scale_x = 1.0f;
        scale_y = (kPictureHeight + 2.0f * canvas.margin_y) / kPictureHeight * kEfbHeight / g_canvas_height;
        offset_y = 1.0f - scale_y;
    } else if (kind == render::kWide) {
        scale_x = 1.0f;
    }
    ProjectionState& p = g_projection;
    p.x_offset *= scale_x;
    p.x_scale *= scale_x;
    p.y_offset = p.y_offset * scale_y + offset_y;
    p.y_scale *= scale_y;
    if (right_edge) {
        p.x_offset += 2.0f * canvas.margin_x / g_canvas_width;
    }
}

/// Everything a run needs from the registers. `count` is the number of its draws, and they lie in g_run if the picture is
/// wider than the game's.
void begin_run_state(uint32_t count) {
    render::finish_frame();
    count_indirect(count);
    begin_vertex_arrays();
    lighting::begin(g_xf);
    begin_texture_coordinates();
    begin_projection();
    if (ghosts::active() && screen_camera() && g_projection.e != 0.0f && g_projection.f / g_projection.e > kWorldFar) {
        const ProjectionState& seen = g_projection;
        render::Canvas shown = render::canvas();
        ghosts::set_projection({seen.a, seen.b, seen.c, seen.d, seen.x_scale, seen.x_offset, seen.y_scale, seen.y_offset, shown.margin_x, shown.margin_y});
    }
    fit_canvas(count);
    begin_colors();
    g_recording = render::interpolating();
}

void draw_run(uint32_t count) {
    const uint32_t helpers = run_helpers();
    static const bool check = std::getenv("WP_CHECK_DRAWS") != nullptr;
    begin_run_state(count);
    if (!g_log_draws && !g_capture && run_of_triangles() && (!g_recording || run_in_lists()) && render::transforms_vertices()) {
        pack_run(count);
    } else if (count >= kParallelRun && helpers != 0 && !g_log_draws && !g_capture) {
        build_run(count);
        for (uint32_t i = 0; i < count; i++) {
            if (check) {
                check_draw(i);
            }
            submit_draw(g_outputs[i]);
        }
    } else {
        for (uint32_t i = 0; i < count; i++) {
            build_draw(g_run[i], g_scratch[0], g_outputs[kRunLimit]);
            submit_draw(g_outputs[kRunLimit]);
        }
    }
    g_run.clear();
}

inline void flush_run() {
    if (!g_run.empty()) {
        draw_run(static_cast<uint32_t>(g_run.size()));
    }
}

/// A display list that does nothing but draw triangles in one vertex format, the way the game stores what does not move.
/// Such a list has hundreds of short strips. As long as nobody writes to it, it is known what they add up to.
struct ListShape {
    uint64_t place = 0;   // Address and length.
    uint64_t written = 0; // State of its memory when it was read.
    uint64_t wake = 0;    // It changes all the time: not looked at before this picture.
    uint32_t formats[5] = {};
    uint32_t changes = 0;
    uint32_t draws = 0;
    uint32_t vertices = 0;
    uint32_t indices = 0;
    const uint8_t* first = nullptr;
    const uint8_t* last = nullptr;
    uint8_t format = 0;
    bool plain = false;
    uint32_t kept_generation = 0;
    KeptFormat kept_format = {}; // For which it was looked up.
    KeptList* kept = nullptr;
};

constexpr uint32_t kShapes = 4096;
constexpr uint32_t kShapeChanges = 4;
ListShape g_shapes[kShapes];

void current_formats(uint32_t format, uint32_t (&formats)[5]) {
    formats[0] = g_vat[0][format];
    formats[1] = g_vat[1][format];
    formats[2] = g_vat[2][format];
    formats[3] = g_vcd_low;
    formats[4] = g_vcd_high;
}

KeptList* kept_for(ListShape& shape) {
    if (!worth_keeping(shape.vertices)) {
        return nullptr;
    }
    const KeptFormat format = kept_format();
    if (shape.kept_generation != g_kept_generation || !(shape.kept_format == format)) {
        shape.kept = &kept_list(format, shape.first, shape.last, shape.draws, shape.vertices, shape.indices);
        shape.kept_format = format;
        shape.kept_generation = g_kept_generation;
    }
    return g_kept_frame < shape.kept->wake ? nullptr : shape.kept;
}

/// Counts what a list draws, and puts its draws into g_run if asked to. False if there is anything else in the list.
bool read_shape(ListShape& shape, const uint8_t* data, uint32_t length, bool collect) {
    shape.draws = 0;
    shape.vertices = 0;
    shape.indices = 0;
    const Layout* layout = nullptr;
    uint32_t at = 0;
    while (at < length) {
        const uint8_t command = data[at];
        if (command == kCommandNop) {
            at++;
            continue;
        }
        if (!(command & kCommandDrawMask) || ((command >> 3) & 7) >= 5 || at + 3 > length || (layout && (command & 7) != shape.format)) {
            return false;
        }
        if (!layout) {
            shape.format = command & 7;
            layout = &make_layout(shape.format);
            shape.first = data + at + 3;
        }
        const DrawJob job{data + at + 3, layout, be16(data + at + 1), command, true};
        const size_t size = 3 + static_cast<size_t>(job.count) * layout->size;
        if (at + size > length || shape.draws == kShapeLimit || shape.vertices + job.count > 0xFFFF) {
            return false;
        }
        if (collect) {
            g_places[shape.draws] = {shape.vertices, shape.indices};
            g_run.push_back(job);
        }
        shape.last = job.data;
        shape.draws++;
        shape.vertices += job.count;
        shape.indices += index_count(job);
        at += static_cast<uint32_t>(size);
    }
    return shape.draws != 0 && shape.indices != 0;
}

/// Draws a list as one if it is of that kind. False if it has to be gone through command by command.
bool draw_shape(uint32_t address, uint32_t length) {
    static const bool wanted = std::getenv("WP_READ_LISTS") == nullptr;
    if (!wanted || !written::known() || length == 0 || !g_render_enabled || g_drawing_skipped.load(std::memory_order_relaxed) || g_log_draws || g_capture) {
        return false;
    }
    const uint8_t* data = host(address);
    ListShape& shape = g_shapes[((address >> 5) ^ (address >> 17)) % kShapes];
    const uint64_t place = (static_cast<uint64_t>(address) << 32) | length;
    if (shape.place != place) {
        shape = {};
        shape.place = place;
        shape.written = ~0ull;
    }
    if (g_kept_frame < shape.wake) {
        return false;
    }
    const uint64_t state = written::state(data, length);
    uint32_t formats[5];
    current_formats(shape.format, formats);
    if (shape.written != state || (shape.plain && std::memcmp(shape.formats, formats, sizeof formats) != 0)) {
        if (shape.written != ~0ull && ++shape.changes >= kShapeChanges) {
            shape.changes = 0;
            shape.wake = g_kept_frame + kKeptSleepFrames;
        }
        shape.written = state;
        shape.plain = read_shape(shape, data, length, false);
        shape.kept_generation = 0;
        current_formats(shape.format, shape.formats);
    }
    if (!shape.plain) {
        return false;
    }
    const render::Canvas canvas = render::canvas();
    if (canvas.margin_x != 0 || canvas.margin_y != 0 || render::interpolating() || !render::transforms_vertices()) {
        return false;
    }
    flush_run();
    const uint32_t cull = (g_bp[0x00] >> 14) & 3;
    if (cull != 3) {
        begin_run_state(shape.draws);
        const uint32_t rows = begin_packed_run();
        KeptList* list = keeps_models() && !verifies_kept() ? kept_for(shape) : nullptr;
        uint64_t now = state;
        KeptVersion* const held = list && list->compared && list->unannounced < kUnannounced && kept_written(*list, shape.vertices, now) && now == list->written &&
                                          !written::recheck(g_kept_frame, reinterpret_cast<uintptr_t>(shape.first) >> 5)
                                      ? stored_version(*list, kept_registers(*list, list->memory))
                                      : nullptr;
        if (held && render::draw_kept(describe_run(shape.vertices, shape.indices, rows, cull), held->kept)) {
            g_kept_drawn++;
            held->drawn = g_kept_frame;
        } else {
            const ListShape before = shape;
            const bool same = read_shape(shape, data, length, true) && shape.draws == before.draws && shape.vertices == before.vertices && shape.indices == before.indices;
            if (!same) {
                g_run.clear();
                shape.place = 0;
                if (written::state(data, length) == state) {
                    written::missed("a display list", address);
                }
                return false;
            }
            pack_part(0, shape.draws, shape.vertices, shape.indices, rows, cull, data, length);
            g_run.clear();
        }
    }
    g_stats.draws += shape.draws;
    g_stats.vertices += shape.vertices;
    return true;
}

void draw_primitive(uint8_t command, const uint8_t* data, uint32_t count, const Layout& layout) {
    if (!g_render_enabled || g_drawing_skipped.load(std::memory_order_relaxed)) {
        return;
    }
    g_run.push_back({data, &layout, count, command, g_in_list});
    if (g_run.size() == kRunLimit) {
        flush_run();
    }
}

void report_copy() {
    if (!g_log || g_logged_copies >= kMaxLoggedCopies) {
        return;
    }
    g_logged_copies++;
    std::fprintf(stderr, "GX copy: draws=%u vertices=%u bp=%u cp=%u xf=%u lists=%u unknown=%u\n", g_stats.draws,
                 g_stats.vertices, g_stats.bp_writes, g_stats.cp_writes, g_stats.xf_words, g_stats.lists,
                 g_stats.unknown);
    g_stats = Statistics{};
}

void capture_frame_boundary() {
    if (g_capture) {
        std::fprintf(g_capture, "end of frame, %d draws\n", g_capture_draws);
        std::fclose(g_capture);
        g_capture = nullptr;
        render::dump_copies(nullptr);
        char image[80];
        std::snprintf(image, sizeof image, "%s.png", g_capture_name);
        video::save_next_frame(image);
        std::fprintf(stderr, "GX capture saved to %s.txt and %s.png", g_capture_name, g_capture_name);
        std::fputc(10, stderr);
        log::write("gx", "capture saved to %s.txt and %s.png", g_capture_name, g_capture_name);
        return;
    }
    static const char* scheduled = std::getenv("WP_CAPTURE_AT");
    static const auto start = std::chrono::steady_clock::now();
    bool due = false;
    if (scheduled) {
        static const char* next = scheduled;
        if (*next && std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() >= std::atof(next)) {
            due = true;
            const char* comma = std::strchr(next, ',');
            next = comma ? comma + 1 : next + std::strlen(next);
        }
    }
    if (!due) {
        return;
    }
    std::error_code created;
    std::filesystem::create_directories("captures", created);
    char path[80];
    while (true) {
        std::snprintf(g_capture_name, sizeof g_capture_name, "captures/gx_capture_%03d", ++g_capture_index);
        std::snprintf(path, sizeof path, "%s.txt", g_capture_name);
        FILE* existing = std::fopen(path, "rb");
        if (!existing) {
            break;
        }
        std::fclose(existing);
    }
    g_capture = std::fopen(path, "w");
    render::dump_copies(g_capture_name);
    g_capture_draws = 0;
    g_capture_first = true;
}

// The setting is about the finished picture, which the game blurs up and down against the flicker of a television. The glow
// is built from copies with weights of their own, and they are part of how it looks.
render::CopyFilter copy_filter(uint32_t control) {
    static constexpr float kGamma[4] = {1.0f, 1.7f, 2.2f, 2.2f};
    uint64_t bits = g_bp[0x53] | (static_cast<uint64_t>(g_bp[0x54]) << 24);
    uint32_t weights[7];
    for (int i = 0; i < 7; i++) {
        weights[i] = static_cast<uint32_t>((bits >> (6 * i)) & 0x3F);
    }
    render::CopyFilter filter;
    filter.coefficients[0] = weights[0] + weights[1];
    filter.coefficients[1] = weights[2] + weights[3] + weights[4];
    filter.coefficients[2] = weights[5] + weights[6];
    static const settings::LiveFlag filter_enabled("video.copy_filter", "WP_COPY_FILTER");
    if ((control & kCopyToFramebuffer) != 0 && !filter_enabled()) {
        filter.coefficients[1] += filter.coefficients[0] + filter.coefficients[2];
        filter.coefficients[0] = 0;
        filter.coefficients[2] = 0;
    }
    filter.gamma = kGamma[(control >> 7) & 3];
    filter.clamp_top = (control & 1) != 0;
    filter.clamp_bottom = (control & 2) != 0;
    return filter;
}

std::atomic<uint32_t> g_frame_holds{0};
std::atomic<uint32_t> g_long_holds{0};
std::atomic<int64_t> g_gpu_asleep_ns{0};
std::atomic<int64_t> g_frame_asleep_ns{0};
std::atomic<bool> g_frame_late{false};

void execute_copy(uint32_t value) {
    g_copy_total++;
    report_copy();
    if (!g_render_enabled || g_drawing_skipped.load(std::memory_order_relaxed)) {
        return;
    }
    if (g_capture && !(value & kCopyToFramebuffer)) {
        std::fprintf(g_capture, "copy to texture at %06x, source %06x size %06x, control %06x, pixel format %06x\n", g_bp[0x4B] << 5, g_bp[0x49], g_bp[0x4A], value, g_bp[0x43]);
    }
    if (value & kCopyToFramebuffer) {
        g_kept_frame++;
        capture_frame_boundary();
        uint32_t source = g_bp[0x49];
        uint32_t size = g_bp[0x4A];
        int x = static_cast<int>(source & 0x3FF);
        int y = static_cast<int>((source >> 10) & 0x3FF);
        int width = static_cast<int>(size & 0x3FF) + 1;
        int height = static_cast<int>((size >> 10) & 0x3FF) + 1;
        {
            g_frames++;
            g_frames_drawn++;
            auto now = std::chrono::steady_clock::now();
            static auto previous_frame = now;
            double frame_ms = std::chrono::duration<double>(now - previous_frame).count() * 1000.0;
            previous_frame = now;
#ifdef WP_SWITCH_PERF_DIAGNOSTICS
            static double frame_cpu = std::numeric_limits<double>::quiet_NaN();
            static double frame_gpu = std::numeric_limits<double>::quiet_NaN();
#else
            static double frame_cpu = 0.0;
            static double frame_gpu = 0.0;
#endif
            static const ThreadClock frame_gpu_clock = current_thread_clock();
#ifdef WP_SWITCH_PERF_DIAGNOSTICS
            double cpu_now = g_cpu_clock_known.load() ? thread_seconds(g_cpu_clock) : std::numeric_limits<double>::quiet_NaN();
#else
            double cpu_now = g_cpu_clock_known.load() ? thread_seconds(g_cpu_clock) : 0.0;
#endif
            double gpu_now = thread_seconds(frame_gpu_clock);
            double waited_ms = static_cast<double>(g_frame_asleep_ns.exchange(0)) / 1e6;
            if (frame_ms > kSlowFrameMs) {
#ifdef WP_SWITCH_PERF_DIAGNOSTICS
                if (std::isfinite(cpu_now) && std::isfinite(frame_cpu) && std::isfinite(gpu_now) && std::isfinite(frame_gpu)) {
                    log::write("frame", "slow guest copy interval %.0f ms (game CPU %.0f ms, graphics CPU %.0f ms, graphics queue wait %.0f ms)", frame_ms,
                               (cpu_now - frame_cpu) * 1000.0, (gpu_now - frame_gpu) * 1000.0, waited_ms);
                } else {
                    log::write("frame", "slow guest copy interval %.0f ms (thread CPU times unavailable, graphics queue wait %.0f ms)", frame_ms, waited_ms);
                }
#else
                log::write("frame", "slow frame: %.0f ms (game thread working %.0f ms, graphics thread working %.0f ms and waiting for the game %.0f ms)", frame_ms,
                           (cpu_now - frame_cpu) * 1000.0, (gpu_now - frame_gpu) * 1000.0, waited_ms);
#endif
            }
            frame_cpu = cpu_now;
            frame_gpu = gpu_now;
            double seconds = std::chrono::duration<double>(now - g_fps_start).count();
            if (seconds >= 1.0) {
                int real_frames = g_frames;
                g_frames += static_cast<int>(render::take_interpolated_frames());
                uint32_t batches = 0;
                uint32_t vertices = 0;
                double batch_seconds = 0.0;
                render::take_statistics(batches, vertices, batch_seconds);
                uint32_t write_backs = 0;
                double write_back_seconds = 0.0;
                render::take_copy_statistics(write_backs, write_back_seconds);
                if (g_log_fps) {
                    std::fprintf(stderr, "fps %.1f batches %u vertices %u cpu-side draw time %.0f ms", g_frames / seconds, batches, vertices, batch_seconds * 1000.0);
                    std::fputc(10, stderr);
                }
                log::write("fps", "%.1f fps, %u draw batches, %u vertices, %.0f ms drawing, %u draws with indirect texturing, %u with wrapped coordinates, %u presents skipped", g_frames / seconds, batches,
                           vertices, batch_seconds * 1000.0, g_indirect_draws, g_coordinate_draws, g_skipped_presents.exchange(0));
#ifdef WP_SWITCH2_SAMPLER
                switch_profiler::set_wanted(real_frames > 0 && vertices / static_cast<uint32_t>(real_frames) > 60000);
#endif
                if (g_kept_drawn + g_kept_decoded + g_kept_verified != 0) {
                    log::write("models", "%u runs drawn from video memory, %u decoded, %u stored, %u KB compared, %zu lists known, %u verified, %u differ", g_kept_drawn, g_kept_decoded,
                               g_kept_stored, static_cast<unsigned>(g_kept_checked >> 10), g_kept.size(), g_kept_verified, g_kept_different);
                    std::string reasons;
                    for (uint32_t i = 0; i < kUnpackedReasons; i++) {
                        if (g_unpacked_runs[i] != 0) {
                            reasons += std::string(reasons.empty() ? "" : ", ") + kUnpackedNames[i] + " " + std::to_string(g_unpacked_runs[i]) + " (" + std::to_string(g_unpacked_vertices[i]) + ")";
                        }
                    }
                    log::write("models", "runs (vertices) unpacked: %s", reasons.c_str());
                }
                std::memset(g_unpacked_runs, 0, sizeof g_unpacked_runs);
                std::memset(g_unpacked_vertices, 0, sizeof g_unpacked_vertices);
                g_kept_verified = 0;
                g_kept_drawn = 0;
                g_kept_decoded = 0;
                g_kept_stored = 0;
                g_kept_checked = 0;
#ifdef WP_SWITCH_PERF_DIAGNOSTICS
                static double previous_cpu = std::numeric_limits<double>::quiet_NaN();
                static double previous_gpu = std::numeric_limits<double>::quiet_NaN();
                double cpu = g_cpu_clock_known.load() ? thread_seconds(g_cpu_clock) : std::numeric_limits<double>::quiet_NaN();
#else
                static double previous_cpu = 0.0;
                static double previous_gpu = 0.0;
                double cpu = g_cpu_clock_known.load() ? thread_seconds(g_cpu_clock) : 0.0;
#endif
                static const ThreadClock gpu_clock = current_thread_clock();
                double gpu = thread_seconds(gpu_clock);
                log::write("copies", "%u EFB copies written back to RAM, %.1f ms waiting for the GPU", write_backs, write_back_seconds * 1000.0);
                log::write("memory", "%zu MB private memory, %zu KB of graphics commands queued, timers held %u times for a token, %u for over 4 ms", private_memory_mb(),
                           g_queued_bytes.load() >> 10, g_frame_holds.exchange(0), g_long_holds.exchange(0));
                double idle = idle_share();
                double asleep = static_cast<double>(g_gpu_asleep_ns.exchange(0)) / 1e7 / seconds;
#ifdef WP_SWITCH_PERF_DIAGNOSTICS
                if (std::isfinite(cpu) && std::isfinite(previous_cpu) && std::isfinite(gpu) && std::isfinite(previous_gpu)) {
                    log::write("threads", "game thread CPU %.0f%% (guest idle %.0f%%), graphics thread CPU %.0f%%, graphics queue wait %.0f%% (wall window %.2f s)",
                               (cpu - previous_cpu) * 100.0 / seconds, idle * 100.0, (gpu - previous_gpu) * 100.0 / seconds, asleep, seconds);
                } else {
                    log::write("threads", "thread CPU times unavailable; graphics queue wait %.0f%% (wall window %.2f s)", asleep, seconds);
                }
#else
                if (idle >= 0.0) {
                    log::write("threads", "CPU thread busy %.0f%% (guest idle %.0f%%), GPU thread busy %.0f%%, without work %.0f%%", (cpu - previous_cpu) * 100.0 / seconds, idle * 100.0,
                               (gpu - previous_gpu) * 100.0 / seconds, asleep);
                } else {
                    log::write("threads", "CPU thread busy %.0f%%, GPU thread busy %.0f%%, without work %.0f%%", (cpu - previous_cpu) * 100.0 / seconds, (gpu - previous_gpu) * 100.0 / seconds, asleep);
                }
#endif
                publish_performance(g_frames / seconds, real_frames / seconds, seconds, idle >= 0.0 ? (1.0 - idle) * 100.0 : -1.0, std::clamp(100.0 - asleep, 0.0, 100.0));
                previous_cpu = cpu;
                previous_gpu = gpu;
                g_indirect_draws = 0;
                g_coordinate_draws = 0;
                video::update_statistics(g_frames / seconds);
                g_frames = 0;
                g_fps_start = now;
            }
        }
        if (!g_screen_hidden.load()) {
#ifdef WP_SWITCH_DIAGNOSTICS
            static std::atomic_flag visible = ATOMIC_FLAG_INIT;
            if (!visible.test_and_set()) WP_SWITCH_MARK("presentation: copying first visible guest frame");
#endif
            render::copy_to_framebuffer(x, y, width, height, (g_bp[0x43] & 7) == kPixelFormatZ24, copy_filter(value));
        } else {
#ifdef WP_SWITCH_DIAGNOSTICS
            static std::atomic_flag hidden = ATOMIC_FLAG_INIT;
            if (!hidden.test_and_set()) WP_SWITCH_MARK("presentation: guest frame copy skipped while screen hidden");
#endif
        }
    } else {
        uint32_t source = g_bp[0x49];
        uint32_t size = g_bp[0x4A];
        int x = static_cast<int>(source & 0x3FF);
        int y = static_cast<int>((source >> 10) & 0x3FF);
        int width = static_cast<int>(size & 0x3FF) + 1;
        int height = static_cast<int>((size >> 10) & 0x3FF) + 1;
        uint32_t address = kRamBase | ((g_bp[0x4B] & 0xFFFFFF) << 5);
        uint32_t coded = (value >> 3) & 15;
        uint32_t format = coded / 2 + (coded & 1) * 8;
        render::copy_to_texture(address, g_bp[0x4D] & 0x3FF, x, y, width, height, (value & (1u << 9)) != 0, format, (value & (1u << 15)) != 0, (g_bp[0x43] & 7) == kPixelFormatZ24,
                                (g_bp[0x43] & 7) == kPixelFormatRgba6Z24, copy_filter(value));
    }
    if (value & kCopyClear) {
        uint32_t source = g_bp[0x49];
        uint32_t size = g_bp[0x4A];
        render::clear(static_cast<int>(source & 0x3FF), static_cast<int>((source >> 10) & 0x3FF), static_cast<int>(size & 0x3FF) + 1,
                      static_cast<int>((size >> 10) & 0x3FF) + 1);
    }
}

std::atomic<bool> g_finish_pending{false};
constexpr uint32_t kTokenRaised = 0x10000;
std::atomic<uint32_t> g_token_pending{0}; // The token with kTokenRaised, in one value: the next one can arrive at any moment.
std::atomic<uint32_t> g_token{0};
// The game's handlers confirm an interrupt at their end. What the graphics chip has raised meanwhile is another one and has to
// stay: PokéPark 2 keeps a list of two tokens on the way and writes past its end when one of them never arrives.
bool g_finish_taken = false;
std::atomic<uint32_t> g_token_sent{0};
std::atomic<uint32_t> g_token_done{0};
std::mutex g_interrupt_lock;
std::condition_variable g_interrupt_raised;

#ifdef _WIN32
const HANDLE g_interrupt_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
#endif

void raise_interrupt() {
    g_interrupt_lock.lock();
    g_interrupt_lock.unlock();
    g_interrupt_raised.notify_all();
#ifdef _WIN32
    SetEvent(g_interrupt_event);
#endif
}

uint64_t g_register_serial = 0;

/// Registers that do something when they are written, whatever they held.
constexpr bool acts(uint32_t reg) {
    return reg == kBpDrawDone || reg == kBpToken || reg == kBpTokenInterrupt || reg == kBpCopyExecute || reg == kBpInvalidateTexture || reg == kBpLoadTlut;
}

void load_bp(uint32_t word) {
    uint32_t reg = word >> 24;
    uint32_t value = word & 0xFFFFFF;
    flush_run();
    g_stats.bp_writes++;
    note_register(0, reg, value);
    if (reg == kBpMask) {
        g_bp_mask = value;
        return;
    }
    uint32_t mask = g_bp_mask;
    g_bp_mask = 0xFFFFFF;
    const bool konst = reg >= 0xE0 && reg <= 0xE7 && (value & (1u << 23));
    uint32_t& held = konst ? g_konst[reg - 0xE0] : g_bp[reg];
    const uint32_t next = (held & ~mask) | (value & mask);
    if (held == next && !acts(reg)) {
        return; // Nine of ten: the game sends all of a material again for every model.
    }
    g_register_serial++;
    held = next;
    if (konst) {
        return;
    }
    if (reg == kBpDrawDone && (value & 2)) {
        render::finish_copies();
        g_finish_pending = true;
        raise_interrupt();
        render::finish_frame();
    } else if (reg == kBpToken || reg == kBpTokenInterrupt) {
        render::finish_copies();
        g_token = value & 0xFFFF;
        if (reg == kBpTokenInterrupt) {
            g_token_pending = kTokenRaised | (value & 0xFFFF);
            g_token_done = value & 0xFFFF;
            raise_interrupt();
        }
        render::finish_frame();
    } else if (reg == kBpCopyExecute) {
        execute_copy(g_bp[reg]);
    } else if (reg == kBpInvalidateTexture) {
        render::invalidate_textures();
    } else if (reg == kBpLoadTlut) {
        uint32_t address = kRamBase | ((g_bp[0x64] & 0xFFFFFF) << 5);
        render::load_tlut(address, (g_bp[reg] & 0x3FF) << 9, ((g_bp[reg] >> 10) & 0x7FF) << 5);
    }
}

void load_cp(uint8_t reg, uint32_t value) {
    flush_run();
    if (reg == kCpRightAnchor) {
        g_right_anchor = value != 0;
        return;
    }
    g_stats.cp_writes++;
    note_register(1, reg, value);
    auto describe = [value](uint32_t& held) {
        if (held != value) {
            held = value;
            g_format_serial++;
        }
    };
    if (reg == 0x50) {
        describe(g_vcd_low);
    } else if (reg == 0x60) {
        describe(g_vcd_high);
    } else if (reg >= 0x70 && reg < 0x98) {
        describe(g_vat[(reg >> 4) - 7][reg & 7]);
    } else if (reg >= 0xA0 && reg < 0xB0) {
        g_array_base[reg - 0xA0] = value;
    } else if (reg >= 0xB0 && reg < 0xC0) {
        g_array_stride[reg - 0xB0] = value & 0xFF;
    }
}

constexpr uint32_t kXfRegisters = 0x1000;

void write_xf(uint32_t address, uint32_t value) {
    if (address < kXfSize) {
        flush_run();
        if (address >= kXfRegisters) {
            note_register(2, address, value);
        }
        if (g_xf[address] == value) {
            return;
        }
        if (address >= kXfRegisters) {
            g_register_serial++;
        } else if (address < render::kPaletteRows * 4 || (address >= render::kNormalWords && address < render::kNormalWords + render::kNormalRows * 4)) {
            g_palette_serial++;
        }
        g_xf[address] = value;
    }
}

/// Up to 16 words, nearly always a matrix.
void write_xf_words(uint32_t address, const uint8_t* data, uint32_t count) {
    constexpr uint32_t kMost = 16;
    if (count > kMost || address + count > kXfRegisters) {
        for (uint32_t i = 0; i < count; i++) {
            write_xf(address + i, be32(data + 4 * i));
        }
        return;
    }
    flush_run();
    uint32_t* const held = &g_xf[address];
    uint32_t changed = 0;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t word;
        std::memcpy(&word, data + 4 * i, sizeof word);
        word = __builtin_bswap32(word);
        changed |= held[i] ^ word;
        held[i] = word;
    }
    if (changed == 0) {
        return;
    }
    if (address < render::kPaletteRows * 4 || (address + count > render::kNormalWords && address < render::kNormalWords + render::kNormalRows * 4)) {
        g_palette_serial++;
    }
}

void indexed_xf_load(uint8_t command, uint32_t word) {
    uint32_t array = 12 + ((command >> 3) & 3);
    write_xf_words(word & 0xFFF, array_element_live(array, word >> 16), ((word >> 12) & 15) + 1);
}

size_t parse(const uint8_t* data, size_t size, bool list);

size_t parse_one(const uint8_t* data, size_t size, bool list) {
    uint8_t command = data[0];
    if (command == kCommandNop || command == kCommandMetrics || command == kCommandInvalidate) {
        return 1;
    }
    if (command == kCommandLoadCp) {
        if (size < 6) {
            return 0;
        }
        load_cp(data[1], be32(data + 2));
        return 6;
    }
    if (command == kCommandLoadXf) {
        if (size < 5) {
            return 0;
        }
        uint32_t header = be32(data + 1);
        uint32_t count = (header >> 16) + 1;
        if (size < 5 + 4 * static_cast<size_t>(count)) {
            return 0;
        }
        if ((header & 0xFFFF) == render::kViewRegisters && count == render::kViewWords) {
            std::move_backward(render::g_views.begin(), render::g_views.end() - 1, render::g_views.end());
            for (uint32_t i = 0; i < 12; i++) {
                render::g_views[0].view[i] = bits_to_float(be32(data + 5 + 4 * i));
            }
            render::g_views[0].field = bits_to_float(be32(data + 5 + 48));
            return 5 + 4 * static_cast<size_t>(count);
        }
        write_xf_words(header & 0xFFFF, data + 5, count);
        g_stats.xf_words += count;
        return 5 + 4 * static_cast<size_t>(count);
    }
    if ((command & 0xE7) == 0x20) {
        if (size < 5) {
            return 0;
        }
        indexed_xf_load(command, be32(data + 1));
        g_stats.xf_words++;
        return 5;
    }
    if (command == kCommandCallList) {
        if (size < 9) {
            return 0;
        }
        uint32_t address = be32(data + 1);
        uint32_t length = be32(data + 5);
        g_stats.lists++;
        if (static_cast<uint64_t>(address & 0x1FFFFFFF) + length > kPhysicalSize) {
            std::fprintf(stderr, "GX display list out of range: address=%08x length=%08x list=%d\n", address, length, list);
            g_stats.unknown++;
            return 9;
        }
        if (!list && !draw_shape(address, length)) {
            g_in_list = true;
            parse(host(address), length, true);
            g_in_list = false;
        }
        return 9;
    }
    if (command == kCommandLoadBp) {
        if (size < 5) {
            return 0;
        }
        load_bp(be32(data + 1));
        return 5;
    }
    if (command & kCommandDrawMask) {
        if (size < 3) {
            return 0;
        }
        uint32_t count = be16(data + 1);
        const Layout& layout = make_layout(command & 7);
        size_t total = 3 + static_cast<size_t>(count) * layout.size;
        if (size < total) {
            return 0;
        }
        if (g_log_draws && g_copy_total >= g_log_from && g_logged_draws < 60) {
            g_logged_draws++;
            std::fprintf(stderr, "GX draw %02x count=%u size=%u vcd=%08x/%08x\n", command, count, layout.size, g_vcd_low, g_vcd_high);
        }
        draw_primitive(command, data + 3, count, layout);
        g_stats.draws++;
        g_stats.vertices += count;
        return total;
    }
    g_stats.unknown++;
    return 1;
}

size_t parse(const uint8_t* data, size_t size, bool list) {
    size_t offset = 0;
    while (offset < size) {
        size_t used = parse_one(data + offset, size - offset, list);
        if (used == 0) {
            break;
        }
        offset += used;
    }
    if (!list) {
        flush_run();
    }
    return offset;
}

}

const uint32_t* bp_registers() {
    return g_bp;
}

const uint32_t* konst_registers() {
    return g_konst;
}

uint64_t register_serial() {
    return g_register_serial;
}

const uint32_t* xf_registers() {
    return g_xf;
}

uint32_t register32(uint32_t address) {
    uint32_t value;
    std::memcpy(&value, host(address), sizeof value);
    return __builtin_bswap32(value);
}

uint16_t register16(uint32_t address) {
    uint16_t value;
    std::memcpy(&value, host(address), sizeof value);
    return __builtin_bswap16(value);
}

void store16(uint32_t address, uint16_t value) {
    uint16_t stored = __builtin_bswap16(value);
    std::memcpy(host(address), &stored, sizeof stored);
}

void store32(uint32_t address, uint32_t value) {
    uint32_t stored = __builtin_bswap32(value);
    std::memcpy(host(address), &stored, sizeof stored);
}

uint32_t cp_register(uint32_t low) {
    return register16(low) | (static_cast<uint32_t>(register16(low + 2)) << 16);
}

void set_cp_register(uint32_t low, uint32_t value) {
    store16(low, static_cast<uint16_t>(value));
    store16(low + 2, static_cast<uint16_t>(value >> 16));
}

uint8_t g_gather_pipe[kGatherPipeSize];
unsigned g_gather_count = 0;
Pipe g_pipe{};

namespace {

// The registers a full pipe touches, reached as directly as the compiler allows: every 32 bytes of commands pass here.
inline uint32_t load_register(const uint8_t* memory, uint32_t address) {
    uint32_t value;
    std::memcpy(&value, memory + (address & kAddressMask), sizeof value);
    return __builtin_bswap32(value);
}

inline void store_register(uint8_t* memory, uint32_t address, uint32_t value) {
    value = __builtin_bswap32(value);
    std::memcpy(memory + (address & kAddressMask), &value, sizeof value);
}

// Two halves of 16 bits, the low one first.
inline uint32_t halves_swapped(uint32_t value) {
    return (value << 16) | (value >> 16);
}

}

void gather_pipe_burst() {
    uint8_t* memory = g_memory;
    uint32_t pi_write = load_register(memory, kPiFifoWritePointer);
    uint32_t address = pi_write & kFifoPointerMask;
    static_assert(kFifoPointerMask + kGatherPipeSize <= kPhysicalSize); // Every such address lies in memory.
    if (address != 0) {
        std::memcpy(memory + address, g_gather_pipe, kGatherPipeSize);
    }
    uint32_t pi_end = load_register(memory, kPiFifoEnd) & kFifoPointerMask;
    uint32_t next = address == pi_end ? load_register(memory, kPiFifoBase) & kFifoPointerMask : address + kGatherPipeSize;
    store_register(memory, kPiFifoWritePointer, (pi_write & ~kFifoPhysicalMask) | next);
    uint32_t cp_end = halves_swapped(load_register(memory, kCpFifoEndLow)) & kFifoPointerMask;
    uint32_t cp_write = halves_swapped(load_register(memory, kCpWritePointerLow)) & kFifoPointerMask;
    cp_write = cp_write == cp_end ? halves_swapped(load_register(memory, kCpFifoBaseLow)) & kFifoPointerMask : cp_write + kGatherPipeSize;
    store_register(memory, kCpWritePointerLow, halves_swapped(cp_write));
    store_register(memory, kCpReadPointerLow, halves_swapped(cp_write));
    store_register(memory, kCpDistanceLow, 0);
}

bool linked_mode() {
    uint16_t control = register16(kCpControl);
    if ((control & (kCpReadEnable | kCpLinkEnable)) != (kCpReadEnable | kCpLinkEnable)) {
        return false;
    }
    uint32_t pi_base = register32(kPiFifoBase) & kFifoPhysicalMask;
    uint32_t cp_base = cp_register(kCpFifoBaseLow) & kFifoPhysicalMask;
    return cp_base != 0 && pi_base == cp_base;
}

void mark_right_anchor(bool on) {
    push(kCommandLoadCp, 1);
    push(kCpRightAnchor, 1);
    push(on ? 1 : 0, 4);
}

namespace {

// Where the values written to the write-gather pipe go. It depends on three registers that rarely change, so it is
// worked out again only when one of them did.
struct PipeTarget {
    enum Mode : uint8_t { kList, kLinked, kDirect };
    uint32_t pi_base = 0xFFFFFFFF;
    uint32_t cp_base = 0xFFFFFFFF;
    uint16_t control = 0xFFFF;
    Mode mode = kDirect;
};

PipeTarget g_target;

// Values collect here first: adding to the vector for each one costs more than the rest of the work.
constexpr size_t kStageSize = 4096;
uint8_t g_stage[kStageSize + kMostPushedBytes];
size_t g_staged = 0;

// The display list the game is putting together in memory, until it sends commands somewhere else.
uint32_t g_list_from = 0;
uint32_t g_list_to = 0;

// The translated code writes values straight to g_pipe.at, which is a place in g_stage or in the display list in memory.
// What the write-gather pipe and its registers do with them is made up for in one go, when somebody is about to look
// (settle_pipe). Up to g_settled that has happened.
uint8_t* g_settled = nullptr;
// While the pipe is closed or leads to a display list: the last value sent anywhere else was the command byte of a BP
// register write.
bool g_bp_next = false;
constexpr size_t kLargestValue = 8;

// Takes bytes into the write-gather pipe, which passes on 32 at a time.
void gather(const uint8_t* data, size_t count) {
    for (size_t done = 0; done < count;) {
        const size_t part = std::min<size_t>(count - done, kGatherPipeSize - g_gather_count);
        std::memcpy(g_gather_pipe + g_gather_count, data + done, part);
        g_gather_count += static_cast<unsigned>(part);
        done += part;
        if (g_gather_count == kGatherPipeSize) {
            gather_pipe_burst();
            g_gather_count = 0;
        }
    }
}

void settle() {
    const size_t count = static_cast<size_t>(g_pipe.at - g_settled);
    if (count == 0) {
        return;
    }
    if (g_target.mode == PipeTarget::kList) {
        const uint32_t pointer = load_register(g_memory, kPiFifoWritePointer);
        const uint32_t address = pointer & kFifoPhysicalMask;
        const uint32_t next = address + static_cast<uint32_t>(count);
        g_list_from = g_list_to == 0 ? address : std::min(g_list_from, address);
        g_list_to = std::max(g_list_to, next);
        store_register(g_memory, kPiFifoWritePointer, (pointer & ~kFifoPhysicalMask) | next);
    } else {
        if (g_target.mode == PipeTarget::kLinked) {
            gather(g_settled, count);
        }
        g_staged += count;
    }
    g_settled = g_pipe.at;
}

void open_pipe() {
    if (g_target.mode == PipeTarget::kList) {
        constexpr uint32_t kAtOnce = 1u << 16;
        const uint32_t address = load_register(g_memory, kPiFifoWritePointer) & kFifoPhysicalMask;
        g_pipe.at = g_memory + address;
        g_pipe.limit = g_memory + std::min(address + kAtOnce, kFifoPhysicalMask);
    } else {
        g_pipe.at = g_stage + g_staged;
        g_pipe.limit = g_stage + kStageSize - kLargestValue;
    }
    g_settled = g_pipe.at;
    g_pipe.after_bp = g_bp_next && g_target.mode != PipeTarget::kList ? g_pipe.at : nullptr;
}

void close_pipe() {
    settle();
    if (g_pipe.at && g_target.mode != PipeTarget::kList) {
        g_bp_next = g_pipe.after_bp == g_pipe.at;
    }
    g_pipe = {};
    g_settled = nullptr;
}

void flush_stage() {
    settle();
    g_fifo.insert(g_fifo.end(), g_stage, g_stage + g_staged);
    g_staged = 0;
    if (g_pipe.at && g_target.mode != PipeTarget::kList) {
        close_pipe();
        open_pipe();
    }
}

// Commands that wait in g_stage, with those that are not accounted for yet.
size_t staged() {
    return g_staged + (g_target.mode != PipeTarget::kList ? static_cast<size_t>(g_pipe.at - g_settled) : 0);
}

PipeTarget::Mode find_target(uint32_t pi_raw, uint32_t cp_raw, uint16_t control_raw) {
    if (g_list_to > g_list_from) {
        written::mark(g_list_from, g_list_to - g_list_from);
    }
    g_list_from = g_list_to = 0;
    g_target = {pi_raw, cp_raw, control_raw, PipeTarget::kDirect};
    uint32_t pi_base = register32(kPiFifoBase) & kFifoPhysicalMask;
    uint32_t cp_base = cp_register(kCpFifoBaseLow) & kFifoPhysicalMask;
    if (cp_base != 0 && pi_base != cp_base) {
        g_target.mode = PipeTarget::kList;
    } else if (linked_mode()) {
        g_target.mode = PipeTarget::kLinked;
    }
    return g_target.mode;
}

uint8_t swap_bytes(uint8_t value) { return value; }
uint16_t swap_bytes(uint16_t value) { return __builtin_bswap16(value); }
uint32_t swap_bytes(uint32_t value) { return __builtin_bswap32(value); }
uint64_t swap_bytes(uint64_t value) { return __builtin_bswap64(value); }

// Makes sure that the pipe leads where the registers say and has room for this many bytes.
void make_ready(size_t count) {
    const uint8_t* memory = g_memory;
    uint32_t pi_base;
    uint32_t cp_base;
    uint16_t control;
    std::memcpy(&pi_base, memory + (kPiFifoBase & kAddressMask), sizeof pi_base);
    std::memcpy(&cp_base, memory + (kCpFifoBaseLow & kAddressMask), sizeof cp_base);
    std::memcpy(&control, memory + (kCpControl & kAddressMask), sizeof control);
    if (__builtin_expect(pi_base != g_target.pi_base || cp_base != g_target.cp_base || control != g_target.control, 0)) {
        close_pipe();
        find_target(pi_base, cp_base, control);
    }
    if (!g_pipe.at) {
        open_pipe();
    }
    if (g_pipe.at + count > g_pipe.limit + kLargestValue) {
        if (g_target.mode == PipeTarget::kList) {
            close_pipe();
            open_pipe();
        } else {
            flush_stage();
            if (g_fifo.size() >= kFlushThreshold) {
                process();
            }
        }
    }
}

// For what the translated code does not write by itself.
template <typename T>
void push_value(T value) {
    static_assert(sizeof value <= kLargestValue);
    make_ready(sizeof value);
    if constexpr (sizeof value == 4) {
        if (g_pipe.after_bp == g_pipe.at && (value >> 24) == kBpTokenInterrupt && g_target.mode != PipeTarget::kList) {
            g_token_sent = static_cast<uint32_t>(value) & 0xFFFF;
        }
    }
    const T swapped = swap_bytes(value);
    std::memcpy(g_pipe.at, &swapped, sizeof swapped);
    g_pipe.at += sizeof swapped;
    if (sizeof value == 1 && value == kPipeBpCommand) {
        g_pipe.after_bp = g_pipe.at;
    }
}

}

void settle_pipe() {
    close_pipe();
}

void push8(uint8_t value) {
    push_value(value);
}

void push16(uint16_t value) {
    push_value(value);
}

void push32(uint32_t value) {
    push_value(value);
}

void push64(uint64_t value) {
    push_value(value);
}

void push_bytes(const uint8_t* data, size_t count) {
    make_ready(count);
    std::memcpy(g_pipe.at, data, count);
    g_pipe.at += count;
    g_pipe.after_bp = nullptr;
}

void push(uint64_t value, unsigned bytes) {
    switch (bytes) {
    case 1:
        push8(static_cast<uint8_t>(value));
        break;
    case 2:
        push16(static_cast<uint16_t>(value));
        break;
    case 4:
        push32(static_cast<uint32_t>(value));
        break;
    default:
        push64(value);
        break;
    }
}

bool take_finish_interrupt() {
    if (!(register16(kPeControl) & kPeFinishEnable)) {
        return false;
    }
    if (!g_finish_pending.exchange(false)) {
        return false;
    }
    g_finish_taken = true;
    return true;
}

bool take_token_interrupt() {
    const uint32_t raised = register16(kPeControl) & kPeTokenEnable ? g_token_pending.exchange(0) : 0;
    store16(kPeToken, static_cast<uint16_t>(raised ? raised : g_token.load()));
    return raised != 0;
}

bool interrupt_waiting() {
    return g_token_pending.load(std::memory_order_relaxed) != 0 || g_finish_pending.load(std::memory_order_relaxed);
}

bool frame_owed() {
    static bool holding = false;
    static std::chrono::steady_clock::time_point since;
    bool unreached = g_token_sent.load() != g_token_done.load();
    bool owed = unreached || (g_token_pending.load() != 0 && (register16(kPeControl) & kPeTokenEnable));
    if (!owed) {
        holding = false;
        return false;
    }
    auto now = std::chrono::steady_clock::now();
    if (!holding) {
        holding = true;
        since = now;
        g_frame_holds++;
    }
    if (now - since > std::chrono::milliseconds(100)) {
        return false;
    }
    if (unreached && now - since > std::chrono::milliseconds(4) && !g_frame_late.exchange(true)) {
        g_long_holds++;
    }
    return true;
}

bool take_frame_held() {
    return g_frame_late.exchange(false);
}

void write_pixel_engine_control(uint16_t value) {
    store16(kPeControl, value & (kPeTokenEnable | kPeFinishEnable));
    if ((value & kPeFinishClear) && !std::exchange(g_finish_taken, false)) {
        g_finish_pending = false;
    }
}

void set_screen_hidden(bool hidden) {
    g_screen_hidden = hidden;
}

void set_drawing_skipped(bool skipped) {
    g_drawing_skipped = skipped;
}

namespace {

struct VeilStep {
    float from = 0.0f;
    float to = 0.0f;
    std::chrono::steady_clock::time_point start{};
    double seconds = 0.0;
};

std::mutex g_veil_mutex;
VeilStep g_veil_before;
VeilStep g_veil;

float veil_step_at(const VeilStep& step, std::chrono::steady_clock::time_point at) {
    if (at <= step.start) {
        return step.from;
    }
    double done = step.seconds > 0.0 ? std::chrono::duration<double>(at - step.start).count() / step.seconds : 1.0;
    if (done >= 1.0) {
        return step.to;
    }
    done = done * done * (3.0 - 2.0 * done);
    return static_cast<float>(step.from + (step.to - step.from) * done);
}

float veil_at(std::chrono::steady_clock::time_point at) {
    return veil_step_at(at < g_veil.start ? g_veil_before : g_veil, at);
}

}

void set_veil(float level, double seconds, double delay) {
    std::lock_guard<std::mutex> lock(g_veil_mutex);
    auto now = std::chrono::steady_clock::now();
    auto start = now + std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(std::max(0.0, delay)));
    VeilStep current = now < g_veil.start ? g_veil_before : g_veil;
    VeilStep next{veil_step_at(current, start), std::clamp(level, 0.0f, 1.0f), start, std::max(0.0, seconds)};
    g_veil_before = current;
    g_veil = next;
}

float veil_level() {
    std::lock_guard<std::mutex> lock(g_veil_mutex);
    return veil_at(std::chrono::steady_clock::now());
}

bool veil_moving() {
    std::lock_guard<std::mutex> lock(g_veil_mutex);
    auto now = std::chrono::steady_clock::now();
    auto end = g_veil.start + std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(g_veil.seconds));
    return veil_at(now) > 0.0f || now < end;
}

uint64_t frames_drawn() {
    return g_frames_drawn.load();
}

namespace {

constexpr int kMaxFramesAhead = 2;

struct GpuItem {
    std::vector<uint8_t> bytes;
    std::function<void()> task;
    bool frame = false;
};

struct GpuQueue {
    std::mutex lock;
    std::condition_variable work;
    std::condition_variable space;
    bool asleep = false;  // The graphics thread waits on `work`.
    bool blocked = false; // The game thread waits on `space`.
    std::deque<GpuItem> items;
    std::vector<std::vector<uint8_t>> spare; // Emptied buffers to fill again.
    int frames = 0;
    bool started = false;
};
constexpr size_t kMaxSpareBuffers = 16;

GpuQueue g_gpu;
bool threaded() {
    static const bool value = [] {
        const char* setting = std::getenv("WP_GPU_THREAD");
        return !setting || std::atoi(setting) != 0;
    }();
    return value;
}



#ifdef _WIN32
constexpr auto kProfileWarmUp = std::chrono::seconds(40);
constexpr auto kProfileWritePeriod = std::chrono::seconds(5);

void sample_thread(HANDLE thread, std::string path) {
    struct Sample {
        uint64_t leaf;
        uint64_t frames[6];
    };
    uint64_t base = reinterpret_cast<uint64_t>(GetModuleHandle(nullptr));
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    uint64_t end = base + nt->OptionalHeader.SizeOfImage;
    std::map<std::string, uint32_t> counts;
    auto written = std::chrono::steady_clock::now();
    std::this_thread::sleep_for(kProfileWarmUp);
    while (true) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        Sample sample{};
        SuspendThread(thread);
        CONTEXT context{};
        context.ContextFlags = CONTEXT_FULL;
        if (GetThreadContext(thread, &context)) {
            sample.leaf = context.Rip;
            int found = 0;
            for (int depth = 0; depth < 64 && found < 6 && context.Rip != 0; depth++) {
                if (context.Rip >= base && context.Rip < end) {
                    sample.frames[found++] = context.Rip - base;
                }
                DWORD64 image = 0;
                PRUNTIME_FUNCTION function = RtlLookupFunctionEntry(context.Rip, &image, nullptr);
                if (!function) {
                    if (IsBadReadPtr(reinterpret_cast<void*>(context.Rsp), 8)) {
                        break;
                    }
                    context.Rip = *reinterpret_cast<DWORD64*>(context.Rsp);
                    context.Rsp += 8;
                    continue;
                }
                void* handler_data = nullptr;
                DWORD64 frame = 0;
                RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, context.Rip, function, &context, &handler_data, &frame, nullptr);
            }
        }
        ResumeThread(thread);
        char key[256];
        char module[MAX_PATH] = "exe";
        if (sample.leaf < base || sample.leaf >= end) {
            HMODULE handle = nullptr;
            if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCSTR>(sample.leaf),
                                   &handle) &&
                GetModuleFileNameA(handle, module, sizeof module)) {
                const char* name = std::strrchr(module, 92);
                std::memmove(module, name ? name + 1 : module, std::strlen(name ? name + 1 : module) + 1);
            } else {
                std::strcpy(module, "unknown");
            }
        }
        int length = std::snprintf(key, sizeof key, "%s", module);
        for (uint64_t frame : sample.frames) {
            length += std::snprintf(key + length, sizeof key - length, " %llx", static_cast<unsigned long long>(frame));
        }
        counts[key]++;
        auto now = std::chrono::steady_clock::now();
        if (now - written > kProfileWritePeriod) {
            written = now;
            if (std::FILE* file = std::fopen(path.c_str(), "w")) {
                for (const auto& entry : counts) {
                    std::fprintf(file, "%u %s", entry.second, entry.first.c_str());
                    std::fputc(10, file);
                }
                std::fclose(file);
            }
        }
    }
}
#endif

}

void profile_current_thread(const char* path) {
#ifdef _WIN32
    if (path) {
        HANDLE self = nullptr;
        DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &self, 0, FALSE, DUPLICATE_SAME_ACCESS);
        std::thread(sample_thread, self, std::string(path)).detach();
    }
#else
    (void)path;
#endif
}

namespace {

constexpr int64_t kShortestPresentWait = 100;
constexpr int64_t kLongestPresentWait = 1000;

void sleep_precisely(std::chrono::microseconds span) {
#ifdef _WIN32
    static thread_local HANDLE timer = [] {
        HANDLE precise = CreateWaitableTimerExW(nullptr, nullptr, 2, TIMER_ALL_ACCESS);
        return precise ? precise : CreateWaitableTimerW(nullptr, FALSE, nullptr);
    }();
    LARGE_INTEGER due;
    due.QuadPart = -span.count() * 10;
    if (timer && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) {
        WaitForSingleObject(timer, INFINITE);
        return;
    }
#endif
    std::this_thread::sleep_for(span);
}

void gpu_thread() {
    host_stacks::watch_current_thread("graphics");
#if defined(WP_SWITCH_PERF_DIAGNOSTICS) || defined(WP_SWITCH2_SAMPLER)
    switch_profiler::watch_current_thread(switch_profiler::kGraphics);
#endif
    profile_current_thread(std::getenv("WP_PROFILE_GPU"));
    std::vector<uint8_t> buffer;
    std::vector<uint8_t> emptied;
    while (true) {
        std::unique_lock<std::mutex> hold(g_gpu.lock);
        if (emptied.capacity() != 0 && g_gpu.spare.size() < kMaxSpareBuffers) {
            emptied.clear();
            g_gpu.spare.push_back(std::move(emptied));
        }
        emptied = {};
        if (g_gpu.items.empty()) {
            hold.unlock();
            render::finish_copies();
            render::finish_frame();
            hold.lock();
        }
        while (g_gpu.items.empty()) {
            hold.unlock();
            int64_t due_in = render::service_presents();
            hold.lock();
            auto asleep = std::chrono::steady_clock::now();
            if (due_in >= 0) {
                hold.unlock();
                sleep_precisely(std::chrono::microseconds(std::clamp<int64_t>(due_in, kShortestPresentWait, kLongestPresentWait)));
                hold.lock();
            } else {
                while (g_gpu.items.empty()) {
                    g_gpu.asleep = true;
                    g_gpu.work.wait(hold);
                }
                g_gpu.asleep = false;
            }
            int64_t slept = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - asleep).count();
            g_gpu_asleep_ns += slept;
            g_frame_asleep_ns += slept;
        }
        GpuItem item = std::move(g_gpu.items.front());
        g_gpu.items.pop_front();
        g_queued_bytes -= item.bytes.size();
        bool blocked = g_gpu.blocked;
        hold.unlock();
        if (blocked) {
            g_gpu.space.notify_all();
        }
        render::service_presents();
        if (!item.bytes.empty()) {
            buffer.insert(buffer.end(), item.bytes.begin(), item.bytes.end());
            size_t used = parse(buffer.data(), buffer.size(), false);
            buffer.erase(buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(used));
        }
        if (item.task) {
            item.task();
        }
        emptied = std::move(item.bytes);
        if (item.frame) {
            std::lock_guard<std::mutex> hold(g_gpu.lock);
            g_gpu.frames--;
        }
    }
}

void enqueue(GpuItem item, std::vector<uint8_t>* refill = nullptr) {
    std::unique_lock<std::mutex> hold(g_gpu.lock);
    if (refill && !g_gpu.spare.empty()) {
        *refill = std::move(g_gpu.spare.back());
        g_gpu.spare.pop_back();
    }
    if (!g_gpu.started) {
        g_gpu.started = true;
#ifdef __SWITCH2__
        // The driver compiles shaders on this thread, and the 128 KB the console gives a thread are too few for that.
        start_with_stack(size_t{8} << 20, gpu_thread);
#else
        std::thread(gpu_thread).detach();
#endif
    }
    if (item.frame) {
        if (g_gpu.frames >= kMaxFramesAhead) {
            hold.unlock();
            g_skipped_presents++;
#ifdef WP_SWITCH_DIAGNOSTICS
            static std::atomic_flag skipped = ATOMIC_FLAG_INIT;
            if (!skipped.test_and_set()) WP_SWITCH_MARK("presentation: frame task skipped (GPU queue full)");
#endif
            return;
        }
        g_gpu.frames++;
    }
    if (g_queued_bytes.load() >= kMaxQueuedBytes) {
        g_gpu.blocked = true;
        g_gpu.space.wait(hold, [] { return g_queued_bytes.load() < kMaxQueuedBytes; });
        g_gpu.blocked = false;
    }
    g_queued_bytes += item.bytes.size();
    g_gpu.items.push_back(std::move(item));
    // Waking a thread is a call into the system even when it is not asleep.
    bool asleep = g_gpu.asleep;
    g_gpu.asleep = false;
    hold.unlock();
    if (asleep) {
        g_gpu.work.notify_one();
    }
}

}

size_t gpu_backlog() {
    return g_queued_bytes.load();
}

void process() {
    if (!g_cpu_clock_known.load()) {
        g_cpu_clock = current_thread_clock();
        g_cpu_clock_known = true;
#if defined(WP_SWITCH_PERF_DIAGNOSTICS) || defined(WP_SWITCH2_SAMPLER)
        switch_profiler::watch_current_thread(switch_profiler::kGame);
#endif
    }
    if (staged() != 0) {
        flush_stage();
    }
    if (g_fifo.empty()) {
        return;
    }
    if (!threaded()) {
        size_t used = parse(g_fifo.data(), g_fifo.size(), false);
        g_fifo.erase(g_fifo.begin(), g_fifo.begin() + static_cast<std::ptrdiff_t>(used));
        return;
    }
    GpuItem item;
    item.bytes.swap(g_fifo);
    enqueue(std::move(item), &g_fifo);
}

void process_soon() {
    // The graphics thread takes a few milliseconds for a picture: handing it every few hundred bytes only costs time.
    constexpr size_t kEnough = 16384;
    constexpr std::chrono::microseconds kLongest(200);
    static std::chrono::steady_clock::time_point handed{};
    size_t waiting = g_fifo.size() + staged();
    if (waiting == 0 && g_cpu_clock_known.load(std::memory_order_relaxed)) {
        return;
    }
    auto now = std::chrono::steady_clock::now();
    if (waiting < kEnough && now - handed < kLongest) {
        return;
    }
    handed = now;
    process();
}

void wait_for_interrupt(std::chrono::microseconds limit) {
#ifdef _WIN32
    static const HANDLE timer = [] {
        HANDLE precise = CreateWaitableTimerExW(nullptr, nullptr, 2, TIMER_ALL_ACCESS);
        return precise ? precise : CreateWaitableTimerW(nullptr, FALSE, nullptr);
    }();
    LARGE_INTEGER due;
    due.QuadPart = -limit.count() * 10;
    if (timer && g_interrupt_event && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) {
        HANDLE handles[2] = {g_interrupt_event, timer};
        WaitForMultipleObjects(2, handles, FALSE, INFINITE);
        return;
    }
#endif
    std::unique_lock<std::mutex> hold(g_interrupt_lock);
    g_interrupt_raised.wait_for(hold, limit, [] { return g_finish_pending.load() || g_token_pending.load() != 0; });
}

bool wait_for_token(std::chrono::milliseconds limit) {
    process();
    auto end = std::chrono::steady_clock::now() + limit;
    while (g_token_sent.load() != g_token_done.load()) {
        if (std::chrono::steady_clock::now() >= end) {
            return false;
        }
        std::this_thread::yield();
    }
    return true;
}

double facing_area(const float a[3], const float b[3], const float c[3]) {
    const double ax = a[0], ay = a[1], aw = a[2];
    const double bx = b[0], by = b[1], bw = b[2];
    const double cx = c[0], cy = c[1], cw = c[2];
    return ax * (by * cw - cy * bw) - ay * (bx * cw - cx * bw) + aw * (bx * cy - cx * by);
}

void run_frame_task(std::function<void()> task) {
    process();
    if (!threaded()) {
        task();
        return;
    }
    GpuItem item;
    item.task = std::move(task);
    item.frame = true;
    enqueue(std::move(item));
}

}
