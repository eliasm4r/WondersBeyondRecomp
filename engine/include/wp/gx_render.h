#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace wp::gx {

struct ScreenVertex {
    float x;
    float y;
    float z;
    float w;
    float color[2][4];
    float uv[8][3];
};

const uint32_t* bp_registers();
const uint32_t* konst_registers();
const uint32_t* xf_registers();
// Changes whenever a BP, konst or XF control register is written: matrices alone leave it unchanged.
uint64_t register_serial();

}

namespace wp::gx::render {

struct CopyFilter {
    uint32_t coefficients[3] = {0, 64, 0};
    float gamma = 1.0f;
    bool clamp_top = true;
    bool clamp_bottom = true;
};

bool guest_range_valid(uint32_t address, size_t size);
void take_statistics(uint32_t& batches, uint32_t& vertices, double& seconds);
void take_copy_statistics(uint32_t& write_backs, double& wait_seconds);

struct DrawSource {
    uint64_t key = 0;
    uint64_t exact = 0;
    uint32_t camera = 0;
    const float (*positions)[4] = nullptr;
    uint32_t count = 0;
    const uint16_t* source_of = nullptr;
};

constexpr uint16_t kNoSource = 0xFFFF;

const char* api_name();
int auto_scale();
bool interpolating();
void draw(const ScreenVertex* vertices, uint32_t count, const DrawSource* source = nullptr);

#ifdef __3DS__
struct RawVertex {
    float position[3];
    uint8_t color[4];
    float input[3][2];
};

struct RawDraw {
    float rows[4][4];
    float units[3][6][4];
    uint32_t primitive;
    uint32_t count;
    uint32_t cull;
};

struct ModelDraw {
    RawDraw base;
    float bones[30][4];
    float lights[12][4];
    float ambient[4];
    float pick[4];
    float posed;
    uint32_t bone_rows;
    bool lit;
};

struct RawMesh {
    uint8_t* vertices = nullptr;
    uint16_t* indices = nullptr;
    uint32_t index_count = 0;
    uint32_t inputs = 0;
    uint32_t stride = 0;
    uint32_t generation = 0;
    bool model = false;
};

RawVertex* raw_begin(uint32_t count, uint32_t coords[3], uint32_t& channel);
void raw_end(const RawDraw& draw);
bool mesh_begin(uint32_t coords[3], uint32_t& channel);
bool begin_shade();
void end_shade();
bool mesh_store(RawMesh& mesh, uint32_t vertices, uint32_t indices, uint32_t inputs, bool model);
void mesh_finish(RawMesh& mesh, uint32_t vertices);
bool mesh_held(const RawMesh& mesh);
void mesh_draw(const RawDraw& draw, const RawMesh& mesh);
void mesh_draw_model(const ModelDraw& draw, const RawMesh& mesh);
uint32_t raw_triangles(uint32_t primitive, uint32_t base, uint32_t count, uint16_t* indices);
#endif

constexpr uint32_t kRunHeaderRows = 7;
constexpr uint32_t kRunUnitRows = 7;
constexpr uint32_t kRunLightRows = 40;
constexpr uint32_t kRunMaxRows = kRunHeaderRows + kRunUnitRows * 8 + kRunLightRows;
constexpr uint32_t kPaletteRows = 66;
constexpr uint32_t kNormalWords = 0x400;
constexpr uint32_t kNormalRows = 26;

struct VertexRun {
    uint32_t stride = 0;
    uint32_t texture_inputs = 0;
    bool normal = false;
    bool matrix_indices = false;
    uint32_t cull = 0;
    uint32_t vertices = 0;
    uint32_t indices = 0;
    const float (*rows)[4] = nullptr;
    uint32_t row_count = 0;
    const uint32_t* palette = nullptr;
    uint64_t palette_serial = 0;
    uint64_t key = 0;
    uint64_t shape = 0;
    uint32_t camera = 0;
    uint32_t matrix = 0;
};

bool transforms_vertices();
bool begin_run(const VertexRun& run, uint8_t** vertices, uint16_t** indices);

struct KeptRun {
    uint32_t vertex = 0;
    uint32_t index = 0;
    uint32_t generation = 0;
};

bool keep_run(const VertexRun& run, const uint8_t* vertices, const uint16_t* indices, KeptRun& kept, bool placed);
bool draw_kept(const VertexRun& run, const KeptRun& kept);
void reset_kept();
void finish_copies();
void finish_frame();
void copy_to_framebuffer(int x, int y, int width, int height, bool depth, const CopyFilter& filter);
bool present_frame(void* window, double aspect);

struct Canvas {
    int margin_x = 0;
    int margin_y = 0;
    bool world = false;
};

enum CanvasKind : int { kInPicture = 0, kWorld = 1, kStretched = 2, kRightEdge = 3, kWide = 4 };

Canvas canvas();
Canvas shared_canvas();
void set_canvas_kind(int kind);
#ifdef __3DS__
enum View : uint32_t { kTopView, kMapView, kTitleView, kNoticeView, kMenuView, kPadView, kViewCount };
void set_view(uint32_t view);
void freeze_top_picture();
bool set_bottom_picture(const uint16_t* pixels, bool fades_with_top);
bool top_colors(uint16_t& fill, uint16_t& band);
bool top_dark();
#endif
bool canvas_copy(uint32_t address);
int64_t service_presents();
uint32_t take_interpolated_frames();
uint32_t take_late_frames();

struct GpuFigures {
    double vram_used_gb = -1;
    double vram_total_gb = -1;
    std::string adapter;
    int width = 0;
    int height = 0;
    int refresh_hz = 0;
};

GpuFigures gpu_figures();
bool read_frame(std::vector<uint32_t>& pixels, uint32_t& width, uint32_t& height);

struct RecentImage {
    std::vector<uint32_t> pixels;
    uint32_t width = 0;
    uint32_t height = 0;
    bool between = false;
};

bool read_recent(std::vector<RecentImage>& images);
void dump_copies(const char* prefix);
void copy_to_texture(uint32_t address, uint32_t stride, int x, int y, int width, int height, bool half, uint32_t format, bool intensity, bool depth, bool alpha,
                     const CopyFilter& filter);
void invalidate_textures();
void load_tlut(uint32_t address, uint32_t tmem_offset, uint32_t bytes);
void clear(int x, int y, int width, int height);

}
