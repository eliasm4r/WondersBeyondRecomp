struct EffectsImage {
    ID3D11Texture2D* texture = nullptr;
    ID3D11ShaderResourceView* view = nullptr;
    ID3D11RenderTargetView* target = nullptr;
    uint32_t width = 0;
    uint32_t height = 0;
};

enum EffectsPass { kDepthPass, kLightPass, kOpenPass, kExposurePass, kStonePass, kHeightPass, kReliefPass, kBouncePass, kBounceSoftenPass, kGrassPass, kMotePass, kMoteShownPass, kShadePass, kSoftenPass, kAirPass, kAirSoftenPass, kCloudPass, kScenePass, kDownPass, kUpPass, kFinalPass, kWaterPass, kSolidFallsPass, kBehindPass, kEffectsPasses };

constexpr const char* kEffectsEntries[kEffectsPasses] = {"depth_main", "light_main", "open_main", "exposure_main", "stone_main", "height_main", "relief_main", "bounce_main", "air_soften_main", "grass_main", "mote_main", "mote_shown_main", "shade_main", "soften_main", "air_main", "air_soften_main", "cloud_main",
                                                         "scene_main", "down_main",   "up_main",  "final_main",      "water_main", "solid_falls_main", "behind_main"};
constexpr float kEffectsWorldFar = 2000.0f;
constexpr float kEffectsAttractionFar = 500.0f;
constexpr uint32_t kAttractionZone = 9000;
constexpr float kEffectsLayoutScale = 2.4142136f;
constexpr float kEffectsLoadingScale = 5.5f;
constexpr float kEffectsViewportOffset = 342.0f;
constexpr float kEffectsDepthRange = 16777215.0f;
constexpr uint32_t kEffectsWorldRuns = 20;
constexpr uint32_t kSunMapSize = 4096;
constexpr float kSunReach[2] = {450.0f, 2600.0f};
constexpr float kSunDepth = 3000.0f;
constexpr int kGlowLevels = 6;
constexpr UINT kEffectsSources = 26;
constexpr uint32_t kReliefMapSize = 4096;
constexpr uint32_t kHeightMapSize = 2048;
constexpr float kReliefReach = 64.0f;
constexpr uint32_t kGroundMapSize = 2048;
constexpr float kGroundReach = 640.0f;
constexpr float kGroundHeight = 1200.0f;
constexpr int kNormalGraphics = 1;
constexpr int kHighGraphics = 2;
constexpr UINT kBladeCorners = 15;
constexpr UINT kBlades = 4 * 260 * 260;
constexpr UINT kShortBlades = 3 * 200 * 200;
constexpr UINT kMotes = 3300;
constexpr uint64_t kStillFrames = 4;
constexpr float kAdaptation = 0.06f;
constexpr UINT kStones = 2 * 150 * 150;
constexpr INT kDecalBias = -5000;

const char* kSunScreenSource = R"HLSL(
cbuffer Sun : register(b2) {
    row_major float4x4 sun_from_clip;
};

PixelInput sun_main(VertexInput input) {
    PixelInput output = vertex_main(input);
    output.position = mul(sun_from_clip, float4(output.position.xyw, 1.0));
    return output;
}

PixelInput sun_moved(VertexInput input, float4 moved : MOVED0, float4 moved_c0 : MOVED1, float4 moved_c1 : MOVED2) {
    PixelInput output = vertex_moved(input, moved, moved_c0, moved_c1);
    output.position = mul(sun_from_clip, float4(output.position.xyw, 1.0));
    return output;
}
)HLSL";

const char* kSunRunSource = R"HLSL(
cbuffer Sun : register(b2) {
    row_major float4x4 sun_from_clip;
};

PixelInput sun_run(RunInput input) {
    PixelInput output = vertex_run(input);
    output.position = mul(sun_from_clip, float4(output.position.xyw, 1.0));
    return output;
}
)HLSL";

using Matrix = std::array<std::array<float, 4>, 4>;

Matrix product(const Matrix& a, const Matrix& b) {
    Matrix result{};
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
            for (int k = 0; k < 4; k++) {
                result[i][j] += a[i][k] * b[k][j];
            }
        }
    }
    return result;
}

void keep_world(const EffectsCamera& camera);
bool generating();

EffectsImage g_effects_color;
EffectsImage g_effects_behind;
EffectsImage g_effects_behind_depth;
EffectsImage g_effects_shade[2];
EffectsImage g_effects_air[2];
EffectsImage g_effects_cloud;
EffectsImage g_effects_bounce[2];
EffectsImage g_effects_plants;
EffectsImage g_effects_far_depth;
EffectsImage g_effects_far_light;
EffectsImage g_effects_open;
EffectsImage g_ground;
EffectsImage g_relief;
EffectsImage g_heights;
EffectsImage g_effects_flat_depth;
EffectsImage g_effects_relief;
EffectsImage g_effects_exposure;
ID3D11BlendState* g_adapt_blend = nullptr;
uint64_t g_exposure_frame = 0;
EffectsCamera g_effects_drawn;
EffectsCamera g_effects_before;
EffectsCamera g_between_camera;
uint64_t g_effects_drawn_frame = 0;
uint64_t g_effects_before_frame = 0;
bool g_refresh_ground = true;
bool g_refresh_relief = true;
bool g_refresh_far = true;
ID3D11Texture2D* g_relief_depth = nullptr;
ID3D11DepthStencilView* g_relief_target = nullptr;
ID3D11ShaderResourceView* g_relief_depth_view = nullptr;
ID3D11DepthStencilState* g_carve_depth = nullptr;
EffectsImage g_effects_scene;
EffectsImage g_effects_down[kGlowLevels];
EffectsImage g_effects_up[kGlowLevels];
EffectsImage g_effects_water;
EffectsImage g_effects_falls;
EffectsImage g_effects_falls_depth;
ID3D11GeometryShader* g_leaf_shader = nullptr;
ID3D11Buffer* g_leaf_constants = nullptr;
ID3D11BlendState* g_falls_blend = nullptr;
ID3D11PixelShader* g_effects_shader[kEffectsPasses] = {};
ID3D11Buffer* g_effects_constants = nullptr;
ID3D11Texture2D* g_sun_map = nullptr;
ID3D11ShaderResourceView* g_sun_map_view = nullptr;
ID3D11DepthStencilView* g_sun_map_target[2] = {};
ID3D11Buffer* g_sun_matrix[4] = {};
ID3D11VertexShader* g_sun_shader = nullptr;
ID3D11VertexShader* g_sun_moved_shader = nullptr;
ID3D11VertexShader* g_sun_run_shader = nullptr;
ID3D11VertexShader* g_grass_shader = nullptr;
ID3D11VertexShader* g_mote_shader = nullptr;
ID3D11VertexShader* g_stone_shader = nullptr;
ID3D11DepthStencilState* g_decal_depth = nullptr;
ID3D11RasterizerState* g_decal_rasterizer = nullptr;
bool g_extra_decal = false;
ID3D11Texture2D* g_ground_depth = nullptr;
ID3D11DepthStencilView* g_ground_target = nullptr;
ID3D11ShaderResourceView* g_ground_view = nullptr;
ID3D11BlendState* g_mote_blend = nullptr;
ID3D11BlendState* g_mote_shown_blend = nullptr;
ID3D11DepthStencilState* g_grass_depth = nullptr;
ID3D11RasterizerState* g_sun_rasterizer = nullptr;
ID3D11DepthStencilState* g_sun_depth = nullptr;
ID3D11SamplerState* g_sun_sampler = nullptr;
ID3D11BlendState* g_effects_keep_alpha = nullptr;
EffectsCamera g_effects_camera;
int g_extra_pass = kNoExtra;
bool g_effects_world = false;
bool g_effects_done = false;
bool g_effects_failed = false;
bool g_effects_water_clean = false;
bool g_effects_water_seen = false;
bool g_effects_falls_seen = false;
bool g_extra_solid = false;
bool g_behind_stale = false;
bool g_effects_behind_kept = false;
bool g_sun_ready = false;
uint32_t g_effects_parts = ~0u;
uint64_t g_fog_frame = 0;
uint32_t g_effects_world_runs = 0;

constexpr const char* kLeafEntry = "leaf_grow";
constexpr const char* kEffectsVertexEntries[3] = {"grass_vertex", "mote_vertex", "stone_vertex"};
int g_effects_shader_level = 0;

std::string effects_source(int level) {
    return "#define HIGH " + std::to_string(level == kHighGraphics) + "\n" + kEffectsShaderSource;
}

/// Compiling takes seconds the first time: it is done beside the game, which goes on with the level it had.
bool effects_compiled(int level) {
    static std::atomic<int> left[kHighGraphics + 1] = {};
    static bool started[kHighGraphics + 1] = {};
    constexpr int kShaders = kEffectsPasses + 4;
    if (level == 0) {
        return true;
    }
    if (!started[level]) {
        started[level] = true;
        left[level] = kShaders;
        auto source = std::make_shared<std::string>(effects_source(level));
        auto next = std::make_shared<std::atomic<int>>(0);
        for (int worker = 0; worker < 4; worker++) {
            std::thread([source, next, level] {
                for (int i = (*next)++; i < kShaders; i = (*next)++) {
                    ID3DBlob* code = nullptr;
                    bool leaf = i == kShaders - 1;
                    compile(source->c_str(), leaf ? kLeafEntry : i < 3 ? kEffectsVertexEntries[i] : kEffectsEntries[i - 3], leaf ? "gs_5_0" : i < 3 ? "vs_5_0" : "ps_5_0", &code);
                    release(code);
                    left[level]--;
                }
            }).detach();
        }
    }
    return left[level] == 0;
}

int effects_level() {
    static const settings::LiveNumber wanted("video.effects", "WP_EFFECTS");
    int level = g_effects_failed ? 0 : std::clamp(static_cast<int>(wanted()), 0, kHighGraphics);
    return effects_compiled(level) ? level : g_effects_shader_level;
}

bool effects_wanted() {
    return effects_level() != 0;
}

void release_effects_image(EffectsImage& image) {
    release(image.target);
    release(image.view);
    release(image.texture);
    image = EffectsImage{};
}

void release_effects() {
    for (EffectsImage* image : {&g_effects_color, &g_effects_behind, &g_effects_behind_depth, &g_effects_shade[0], &g_effects_shade[1], &g_effects_air[0], &g_effects_air[1],
                                &g_effects_cloud, &g_effects_scene, &g_effects_water, &g_effects_falls, &g_effects_falls_depth, &g_effects_bounce[0], &g_effects_bounce[1], &g_effects_plants, &g_effects_far_depth, &g_effects_far_light, &g_effects_open, &g_ground, &g_relief, &g_heights, &g_effects_flat_depth, &g_effects_relief, &g_effects_exposure}) {
        release_effects_image(*image);
    }
    for (int i = 0; i < kGlowLevels; i++) {
        release_effects_image(g_effects_down[i]);
        release_effects_image(g_effects_up[i]);
    }
    for (ID3D11PixelShader*& shader : g_effects_shader) {
        release(shader);
    }
    release(g_sun_matrix[2]);
    release(g_sun_matrix[3]);
    for (int i = 0; i < 2; i++) {
        release(g_sun_map_target[i]);
        release(g_sun_matrix[i]);
    }
    release(g_effects_constants);
    release(g_sun_map_view);
    release(g_sun_map);
    release(g_sun_shader);
    release(g_sun_moved_shader);
    release(g_sun_run_shader);
    release(g_sun_rasterizer);
    release(g_sun_depth);
    release(g_sun_sampler);
    release(g_effects_keep_alpha);
    release(g_grass_shader);
    release(g_mote_shader);
    release(g_stone_shader);
    release(g_leaf_shader);
    release(g_leaf_constants);
    release(g_falls_blend);
    release(g_decal_depth);
    release(g_decal_rasterizer);
    release(g_ground_target);
    release(g_ground_view);
    release(g_ground_depth);
    release(g_relief_target);
    release(g_relief_depth_view);
    release(g_relief_depth);
    release(g_carve_depth);
    release(g_adapt_blend);
    release(g_mote_blend);
    release(g_mote_shown_blend);
    release(g_grass_depth);
    g_sun_ready = false;
}

bool effects_image(EffectsImage& image, uint32_t width, uint32_t height, DXGI_FORMAT format, bool smaller = false) {
    width = std::max(width, 1u);
    height = std::max(height, 1u);
    if (image.target && image.width == width && image.height == height) {
        return true;
    }
    release_effects_image(image);
    D3D11_TEXTURE2D_DESC description{};
    description.Width = width;
    description.Height = height;
    description.MipLevels = smaller ? 0 : 1;
    description.MiscFlags = smaller ? D3D11_RESOURCE_MISC_GENERATE_MIPS : 0;
    description.ArraySize = 1;
    description.Format = format;
    description.SampleDesc.Count = 1;
    description.Usage = D3D11_USAGE_DEFAULT;
    description.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    if (FAILED(g_device.device->CreateTexture2D(&description, nullptr, &image.texture)) ||
        FAILED(g_device.device->CreateShaderResourceView(image.texture, nullptr, &image.view)) ||
        FAILED(g_device.device->CreateRenderTargetView(image.texture, nullptr, &image.target))) {
        release_effects_image(image);
        return false;
    }
    image.width = width;
    image.height = height;
    return true;
}


bool load_effects_shaders() {
    int level = effects_level();
    std::string source = effects_source(level);
    ID3D11VertexShader* fresh_vertex[3] = {};
    for (int i = 0; i < 3; i++) {
        ID3DBlob* code = nullptr;
        bool ok = compile(source.c_str(), kEffectsVertexEntries[i], "vs_5_0", &code) &&
                  SUCCEEDED(g_device.device->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &fresh_vertex[i]));
        release(code);
        if (!ok) {
            log::write("video", "the better graphics: %s does not compile", kEffectsVertexEntries[i]);
            release(fresh_vertex[0]);
            release(fresh_vertex[1]);
            return false;
        }
    }
    ID3DBlob* leaf = nullptr;
    release(g_leaf_shader);
    if (!compile(source.c_str(), kLeafEntry, "gs_5_0", &leaf) || FAILED(g_device.device->CreateGeometryShader(leaf->GetBufferPointer(), leaf->GetBufferSize(), nullptr, &g_leaf_shader))) {
        log::write("video", "the better graphics: %s does not compile", kLeafEntry);
    }
    release(leaf);
    ID3D11PixelShader* fresh[kEffectsPasses] = {};
    for (int pass = 0; pass < kEffectsPasses; pass++) {
        ID3DBlob* code = nullptr;
        bool ok = compile(source.c_str(), kEffectsEntries[pass], "ps_5_0", &code) &&
                  SUCCEEDED(g_device.device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &fresh[pass]));
        release(code);
        if (!ok) {
            log::write("video", "the better graphics: %s does not compile", kEffectsEntries[pass]);
            for (ID3D11PixelShader*& shader : fresh) {
                release(shader);
            }
            release(fresh_vertex[0]);
            release(fresh_vertex[1]);
            release(fresh_vertex[2]);
            return false;
        }
    }
    for (int pass = 0; pass < kEffectsPasses; pass++) {
        release(g_effects_shader[pass]);
        g_effects_shader[pass] = fresh[pass];
    }
    release(g_grass_shader);
    release(g_mote_shader);
    release(g_stone_shader);
    g_stone_shader = fresh_vertex[2];
    g_grass_shader = fresh_vertex[0];
    g_mote_shader = fresh_vertex[1];
    g_effects_shader_level = level;
    return true;
}

bool create_sun() {
    ID3D11Device* device = g_device.device;
    D3D11_TEXTURE2D_DESC map{};
    map.Width = kSunMapSize;
    map.Height = kSunMapSize;
    map.MipLevels = 1;
    map.ArraySize = 2;
    map.Format = DXGI_FORMAT_R32_TYPELESS;
    map.SampleDesc.Count = 1;
    map.Usage = D3D11_USAGE_DEFAULT;
    map.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
    bool ok = SUCCEEDED(device->CreateTexture2D(&map, nullptr, &g_sun_map));
    D3D11_SHADER_RESOURCE_VIEW_DESC view{};
    view.Format = DXGI_FORMAT_R32_FLOAT;
    view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
    view.Texture2DArray.MipLevels = 1;
    view.Texture2DArray.ArraySize = 2;
    ok = ok && SUCCEEDED(device->CreateShaderResourceView(g_sun_map, &view, &g_sun_map_view));
    D3D11_BUFFER_DESC buffer{};
    buffer.ByteWidth = sizeof(Matrix);
    buffer.Usage = D3D11_USAGE_DEFAULT;
    buffer.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    ok = ok && SUCCEEDED(device->CreateBuffer(&buffer, nullptr, &g_sun_matrix[2])) && SUCCEEDED(device->CreateBuffer(&buffer, nullptr, &g_sun_matrix[3]));
    for (UINT i = 0; i < 2; i++) {
        D3D11_DEPTH_STENCIL_VIEW_DESC target{};
        target.Format = DXGI_FORMAT_D32_FLOAT;
        target.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DARRAY;
        target.Texture2DArray.FirstArraySlice = i;
        target.Texture2DArray.ArraySize = 1;
        ok = ok && SUCCEEDED(device->CreateDepthStencilView(g_sun_map, &target, &g_sun_map_target[i])) && SUCCEEDED(device->CreateBuffer(&buffer, nullptr, &g_sun_matrix[i]));
    }
    D3D11_BLEND_DESC blend{};
    blend.IndependentBlendEnable = TRUE;
    blend.RenderTarget[1].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    blend.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;
    ok = ok && SUCCEEDED(device->CreateBlendState(&blend, &g_effects_keep_alpha));
    blend.RenderTarget[0].BlendEnable = TRUE;
    blend.RenderTarget[0].SrcBlend = blend.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    blend.RenderTarget[0].DestBlend = blend.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    blend.RenderTarget[0].BlendOp = blend.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    ok = ok && SUCCEEDED(device->CreateBlendState(&blend, &g_mote_blend));
    blend.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
    blend.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    ok = ok && SUCCEEDED(device->CreateBlendState(&blend, &g_falls_blend));
    blend.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;
    blend.RenderTarget[0].SrcBlend = blend.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_BLEND_FACTOR;
    blend.RenderTarget[0].DestBlend = blend.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_BLEND_FACTOR;
    ok = ok && SUCCEEDED(device->CreateBlendState(&blend, &g_adapt_blend));
    map.Width = map.Height = kGroundMapSize;
    map.ArraySize = 1;
    D3D11_DEPTH_STENCIL_VIEW_DESC flat{};
    flat.Format = DXGI_FORMAT_D32_FLOAT;
    flat.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
    D3D11_SHADER_RESOURCE_VIEW_DESC flat_view{};
    flat_view.Format = DXGI_FORMAT_R32_FLOAT;
    flat_view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    flat_view.Texture2D.MipLevels = 1;
    ok = ok && SUCCEEDED(device->CreateTexture2D(&map, nullptr, &g_ground_depth)) && SUCCEEDED(device->CreateDepthStencilView(g_ground_depth, &flat, &g_ground_target)) &&
         SUCCEEDED(device->CreateShaderResourceView(g_ground_depth, &flat_view, &g_ground_view));
    map.Width = map.Height = kReliefMapSize;
    ok = ok && SUCCEEDED(device->CreateTexture2D(&map, nullptr, &g_relief_depth)) && SUCCEEDED(device->CreateDepthStencilView(g_relief_depth, &flat, &g_relief_target)) &&
         SUCCEEDED(device->CreateShaderResourceView(g_relief_depth, &flat_view, &g_relief_depth_view));
    D3D11_RASTERIZER_DESC raster{};
    raster.FillMode = D3D11_FILL_SOLID;
    raster.CullMode = D3D11_CULL_NONE;
    raster.DepthClipEnable = TRUE;
    raster.SlopeScaledDepthBias = 1.5f;
    ok = ok && SUCCEEDED(device->CreateRasterizerState(&raster, &g_sun_rasterizer));
    raster.SlopeScaledDepthBias = 0.0f;
    raster.DepthBias = kDecalBias;
    ok = ok && SUCCEEDED(device->CreateRasterizerState(&raster, &g_decal_rasterizer));
    D3D11_DEPTH_STENCIL_DESC depth{};
    depth.DepthEnable = TRUE;
    depth.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    depth.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    ok = ok && SUCCEEDED(device->CreateDepthStencilState(&depth, &g_sun_depth));
    depth.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    ok = ok && SUCCEEDED(device->CreateDepthStencilState(&depth, &g_decal_depth));
    depth.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    depth.DepthFunc = D3D11_COMPARISON_GREATER_EQUAL;
    ok = ok && SUCCEEDED(device->CreateDepthStencilState(&depth, &g_grass_depth));
    depth.DepthFunc = D3D11_COMPARISON_ALWAYS;
    ok = ok && SUCCEEDED(device->CreateDepthStencilState(&depth, &g_carve_depth));
    D3D11_SAMPLER_DESC sampler{};
    sampler.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
    sampler.BorderColor[0] = 1.0f;
    sampler.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
    ok = ok && SUCCEEDED(device->CreateSamplerState(&sampler, &g_sun_sampler));
    auto vertex = [&](const std::string& source, const char* entry, ID3D11VertexShader** shader) {
        ID3DBlob* code = nullptr;
        bool made = compile(source.c_str(), entry, "vs_5_0", &code) && SUCCEEDED(device->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, shader));
        release(code);
        return made;
    };
    std::string screen = std::string(kShaderSource) + kSunScreenSource;
    return ok && vertex(screen, "sun_main", &g_sun_shader) && vertex(screen, "sun_moved", &g_sun_moved_shader) &&
           vertex(std::string(kRunSource) + kSunRunSource, "sun_run", &g_sun_run_shader);
}

bool prepare_effects() {
    if (g_effects_constants && g_effects_shader_level != effects_level() && !load_effects_shaders()) {
        g_effects_failed = true;
    }
    if (!g_effects_constants) {
        D3D11_BUFFER_DESC constants{};
        constants.ByteWidth = sizeof(EffectsCamera);
        constants.Usage = D3D11_USAGE_DEFAULT;
        constants.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        g_effects_failed = (!g_effects_shader[0] && !load_effects_shaders()) ||
                           FAILED(g_device.device->CreateBuffer(&constants, nullptr, &g_effects_constants)) || FAILED(g_device.device->CreateBuffer(&constants, nullptr, &g_leaf_constants)) || !create_sun();
        if (g_effects_failed) {
            log::write("video", "the better graphics are off: the graphics card refused them");
        }
    }
    uint32_t width = static_cast<uint32_t>(scaled(canvas_width()));
    uint32_t height = static_cast<uint32_t>(scaled(canvas_height()));
    bool ok = !g_effects_failed && effects_image(g_effects_color, width, height, DXGI_FORMAT_R8G8B8A8_UNORM) &&
              effects_image(g_effects_behind, width, height, DXGI_FORMAT_R8G8B8A8_UNORM) && effects_image(g_effects_behind_depth, width, height, DXGI_FORMAT_R32_FLOAT) &&
              effects_image(g_effects_water, width, height, DXGI_FORMAT_R32_FLOAT) && effects_image(g_effects_falls, width, height, DXGI_FORMAT_R8G8B8A8_UNORM, true) && effects_image(g_effects_falls_depth, width, height, DXGI_FORMAT_R32_FLOAT) && effects_image(g_effects_scene, width, height, DXGI_FORMAT_R16G16B16A16_FLOAT) &&
              effects_image(g_effects_exposure, 1, 1, DXGI_FORMAT_R16_FLOAT) && effects_image(g_effects_plants, width, height, DXGI_FORMAT_R8_UNORM) && effects_image(g_effects_far_depth, width / 2, height / 2, DXGI_FORMAT_R32_FLOAT, true) && effects_image(g_effects_open, width / 2, height / 2, DXGI_FORMAT_R8_UNORM) &&
              effects_image(g_ground, kGroundMapSize, kGroundMapSize, DXGI_FORMAT_R8G8B8A8_UNORM) && effects_image(g_effects_flat_depth, width, height, DXGI_FORMAT_R32_FLOAT) && effects_image(g_effects_relief, width, height, DXGI_FORMAT_R8G8B8A8_UNORM) &&
              effects_image(g_relief, kReliefMapSize, kReliefMapSize, DXGI_FORMAT_R8G8B8A8_UNORM, true) && effects_image(g_heights, kHeightMapSize, kHeightMapSize, DXGI_FORMAT_R16_FLOAT, true) &&
              effects_image(g_effects_cloud, width / 2, height / 2, DXGI_FORMAT_R16G16B16A16_FLOAT);
    for (int i = 0; i < 2; i++) {
        ok = ok && effects_image(g_effects_shade[i], width, height, DXGI_FORMAT_R8G8B8A8_UNORM) &&
             effects_image(g_effects_air[i], width / 2, height / 2, DXGI_FORMAT_R16G16B16A16_FLOAT);
    }
    if (effects_level() == kHighGraphics) {
        ok = ok && effects_image(g_effects_far_light, width / 2, height / 2, DXGI_FORMAT_R11G11B10_FLOAT, true) && effects_image(g_effects_bounce[0], width / 2, height / 2, DXGI_FORMAT_R16G16B16A16_FLOAT) &&
             effects_image(g_effects_bounce[1], width / 2, height / 2, DXGI_FORMAT_R16G16B16A16_FLOAT);
    }
    for (int i = 0; i < kGlowLevels; i++) {
        ok = ok && effects_image(g_effects_down[i], width >> (i + 1), height >> (i + 1), DXGI_FORMAT_R11G11B10_FLOAT) &&
             effects_image(g_effects_up[i], width >> (i + 1), height >> (i + 1), DXGI_FORMAT_R11G11B10_FLOAT);
    }
    return ok;
}

void clear_sun() {
    const float none[4] = {};
    ID3D11DeviceContext* context = g_device.context;
    if (g_refresh_relief) {
        context->ClearDepthStencilView(g_relief_target, D3D11_CLEAR_DEPTH, 1.0f, 0);
        context->ClearRenderTargetView(g_relief.target, none);
    }
    if (g_refresh_ground) {
        context->ClearDepthStencilView(g_ground_target, D3D11_CLEAR_DEPTH, 1.0f, 0);
        context->ClearRenderTargetView(g_ground.target, none);
    }
    context->ClearDepthStencilView(g_sun_map_target[0], D3D11_CLEAR_DEPTH, 1.0f, 0);
    if (g_refresh_far) {
        context->ClearDepthStencilView(g_sun_map_target[1], D3D11_CLEAR_DEPTH, 1.0f, 0);
    }
}

// Columns: x, y and w of the clip position, then 1. The depth is not needed, w already holds it.
Matrix eye_from_clip_of(const EffectsCamera& camera) {
    const float* lens = camera.lens;
    const float* screen = camera.screen;
    Matrix eye_from_clip{};
    eye_from_clip[0] = {1.0f / (screen[0] * lens[0]), 0.0f, -screen[1] / (screen[0] * lens[0]) + lens[1] / lens[0], 0.0f};
    eye_from_clip[1] = {0.0f, 1.0f / (screen[2] * lens[2]), -screen[3] / (screen[2] * lens[2]) + lens[3] / lens[2], 0.0f};
    eye_from_clip[2] = {0.0f, 0.0f, -1.0f, 0.0f};
    eye_from_clip[3] = {0.0f, 0.0f, 0.0f, 1.0f};
    return eye_from_clip;
}

// The in-between images mix the eye positions of two frames, so their camera mixes the two views the same way.
EffectsCamera between_camera(const EffectsCamera& before, const EffectsCamera& now, float t) {
    EffectsCamera camera = now;
    auto mix = [t](float from, float to) { return from + (to - from) * t; };
    float axes[3][3];
    float origin[3] = {};
    for (int r = 0; r < 3; r++) {
        for (int i = 0; i < 3; i++) {
            axes[r][i] = mix(before.world_from_eye[i][r], now.world_from_eye[i][r]);
            origin[r] -= mix(before.world_from_eye[i][r] * before.world_from_eye[i][3], now.world_from_eye[i][r] * now.world_from_eye[i][3]);
        }
    }
    auto dot = [](const float (&a)[3], const float (&b)[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    for (int r = 2; r >= 0; r--) {
        for (int done = 2; done > r; done--) {
            float shared = dot(axes[r], axes[done]);
            for (int i = 0; i < 3; i++) {
                axes[r][i] -= shared * axes[done][i];
            }
        }
        float length = std::sqrt(dot(axes[r], axes[r]));
        if (!(length > 0.1f)) {
            return now;
        }
        for (float& value : axes[r]) {
            value /= length;
        }
    }
    for (int i = 0; i < 3; i++) {
        camera.world_from_eye[i][3] = 0.0f;
        for (int r = 0; r < 3; r++) {
            camera.world_from_eye[i][r] = axes[r][i];
            camera.world_from_eye[i][3] -= axes[r][i] * origin[r];
        }
        camera.eye_place[i] = camera.world_from_eye[i][3];
    }
    for (int i = 0; i < 4; i++) {
        camera.lens[i] = mix(before.lens[i], now.lens[i]);
    }
    camera.switches[3] = mix(before.switches[3], now.switches[3]);
    return camera;
}

EffectsCamera effects_camera_at(float t) {
    return g_effects_before_frame + 1 == g_effects_drawn_frame ? between_camera(g_effects_before, g_effects_drawn, t) : g_effects_drawn;
}

void effects_replay_start(float t) {
    g_effects_done = false;
    g_effects_water_clean = false;
    g_effects_water_seen = false;
    g_effects_falls_seen = false;
    g_effects_behind_kept = false;
    if (!g_sun_ready) {
        return;
    }
    // Only the near shadows are drawn again: the other maps stay where the real frame left them.
    g_refresh_ground = g_refresh_relief = g_refresh_far = false;
    clear_sun();
    g_between_camera = effects_camera_at(t);
    g_device.context->UpdateSubresource(g_leaf_constants, 0, nullptr, &g_between_camera, 0, 0);
    Matrix world_from_eye;
    Matrix sun_from_world;
    std::memcpy(world_from_eye.data(), g_between_camera.world_from_eye, sizeof(Matrix));
    std::memcpy(sun_from_world.data(), g_between_camera.sun_from_world[0], sizeof(Matrix));
    Matrix sun_from_clip = product(sun_from_world, product(world_from_eye, eye_from_clip_of(g_between_camera)));
    g_device.context->UpdateSubresource(g_sun_matrix[0], 0, nullptr, sun_from_clip.data(), 0, 0);
}

void effects_frame_start() {
    perf::g_effects_shown = effects_level();
    g_effects_done = false;
    g_effects_world = false;
    g_effects_world_runs = 0;
    g_effects_water_clean = false;
    g_effects_water_seen = false;
    g_effects_falls_seen = false;
    g_effects_behind_kept = false;
}

void effects_draw(EffectsPass pass, ID3D11RenderTargetView* const* targets, UINT count, ID3D11DepthStencilView* depth, uint32_t width, uint32_t height, ID3D11ShaderResourceView* color,
                  ID3D11ShaderResourceView* more);

void keep_behind_water(const BatchState& batch) {
    if (g_extra_pass != kNoExtra || g_effects_done) {
        return;
    }
    g_behind_stale = g_behind_stale || batch.casts;
    if (!batch.water || !(g_effects_parts & settings::kFxWater) || (g_effects_behind_kept && !g_behind_stale) || !effects_wanted() || !prepare_effects() || !create_present_pipeline()) {
        return;
    }
    g_behind_stale = false;
    if (g_effects_behind_kept) {
        // Another pond, whose bed was drawn since: the beds under the water already there stay as they were kept.
        ID3D11DeviceContext* context = g_device.context;
        context->CopyResource(g_effects_color.texture, g_device.target);
        context->RSSetState(g_device.present_rasterizer);
        context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
        context->OMSetDepthStencilState(nullptr, 0);
        context->IASetInputLayout(nullptr);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->VSSetShader(g_device.present_vertex, nullptr, 0);
        ID3D11RenderTargetView* targets[2] = {g_effects_behind.target, g_effects_behind_depth.target};
        effects_draw(kBehindPass, targets, 2, nullptr, g_effects_behind.width, g_effects_behind.height, g_effects_color.view, nullptr);
        return;
    }
    g_device.context->CopyResource(g_effects_behind.texture, g_device.target);
    g_device.context->CopyResource(g_effects_behind_depth.texture, g_device.depth);
    g_effects_behind_kept = true;
}

bool other_light() {
    const EffectsCamera& camera = g_effects_camera;
    return camera.hour[3] + camera.weather[0] + camera.weather[1] + camera.weather[2] > 0.0f;
}

bool falls_taken(const BatchState& batch) {
    return batch.falls && (g_effects_parts & settings::kFxWater) && g_sun_ready && !g_effects_done && effects_wanted() && prepare_effects();
}

bool extra_wanted(const BatchState& batch, int pass) {
    if (pass == kExtraFalls || pass == kExtraFallsDepth) {
        if (!falls_taken(batch)) {
            return false;
        }
        g_extra_solid = (batch.blend & 1) == 0;
        if (!g_effects_falls_seen) {
            const float none[4] = {};
            g_device.context->ClearRenderTargetView(g_effects_falls.target, none);
            g_device.context->ClearRenderTargetView(g_effects_falls_depth.target, none);
            g_effects_falls_seen = true;
        }
        return true;
    }
    if (pass == kExtraLeaves) {
        return batch.leaves && (g_effects_parts & settings::kFxLeaves) && g_sun_ready && !g_effects_done && effects_wanted() && prepare_effects() && g_leaf_shader;
    }
    g_extra_decal = pass == kExtraRelief && batch.decal;
    if (g_effects_done || !(pass == kExtraWater ? batch.water && (g_effects_parts & settings::kFxWater) : batch.casts || g_extra_decal) || !effects_wanted() || !prepare_effects()) {
        return false;
    }
    if (pass != kExtraWater) {
        // The sky follows the camera and would hide the sun. It is the only thing without fog in a zone that has some.
        bool fogged = batch.constants.fog[0] != 0.0f || batch.constants.fog[1] != 0.0f;
        g_fog_frame = fogged ? g_frame : g_fog_frame;
        if (!fogged && g_frame - g_fog_frame < 3) {
            return false;
        }
        bool from_above = pass == kExtraGround || pass == kExtraRelief;
        bool due = pass == kExtraGround ? g_refresh_ground : pass == kExtraRelief ? g_refresh_relief : pass != kExtraSunFar || g_refresh_far;
        return g_sun_ready && due && (!from_above || batch.solid || g_extra_decal);
    }
    if (!g_effects_water_clean) {
        const float none[4] = {};
        g_device.context->ClearRenderTargetView(g_effects_water.target, none);
        g_effects_water_clean = true;
    }
    g_effects_water_seen = true;
    return true;
}

void extra_state(bool moved) {
    ID3D11DeviceContext* context = g_device.context;
    if (g_extra_pass == kExtraLeaves) {
        context->GSSetShader(g_leaf_shader, nullptr, 0);
        context->GSSetConstantBuffers(0, 1, &g_leaf_constants);
        return;
    }
    if (g_extra_pass == kExtraFalls) {
        context->OMSetRenderTargets(1, &g_effects_falls.target, g_device.depth_view);
        context->OMSetBlendState(g_falls_blend, nullptr, 0xFFFFFFFF);
        if (g_extra_solid) {
            context->OMSetDepthStencilState(depth_for(1 | 3 << 1), 0);
            context->PSSetShader(g_effects_shader[kSolidFallsPass], nullptr, 0);
        }
        return;
    }
    if (!g_extra_decal) {
        context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
    }
    if (g_extra_pass == kExtraWater || g_extra_pass == kExtraFallsDepth) {
        constexpr uint32_t kTestOnly = 1 | 3 << 1;
        context->OMSetRenderTargets(1, g_extra_pass == kExtraWater ? &g_effects_water.target : &g_effects_falls_depth.target, g_device.depth_view);
        context->OMSetDepthStencilState(depth_for(kTestOnly), 0);
        context->PSSetShader(g_effects_shader[kWaterPass], nullptr, 0);
        return;
    }
    int map = g_extra_pass - kExtraSunNear;
    bool ground = g_extra_pass == kExtraGround;
    bool relief = g_extra_pass == kExtraRelief;
    if (ground || relief) {
        context->OMSetRenderTargets(1, ground ? &g_ground.target : &g_relief.target, ground ? g_ground_target : g_relief_target);
    } else {
        context->OMSetRenderTargets(0, nullptr, g_sun_map_target[map]);
    }
    context->OMSetDepthStencilState(g_extra_decal ? g_decal_depth : g_sun_depth, 0);
    context->RSSetState(g_extra_decal ? g_decal_rasterizer : g_sun_rasterizer);
    float side = static_cast<float>(ground ? kGroundMapSize : relief ? kReliefMapSize : kSunMapSize);
    D3D11_VIEWPORT viewport{0, 0, side, side, 0.0f, 1.0f};
    context->RSSetViewports(1, &viewport);
    context->VSSetShader(moved ? g_sun_moved_shader : g_sun_shader, nullptr, 0);
    context->VSSetConstantBuffers(2, 1, &g_sun_matrix[map]);
}

void effects_draw(EffectsPass pass, ID3D11RenderTargetView* const* targets, UINT count, ID3D11DepthStencilView* depth, uint32_t width, uint32_t height, ID3D11ShaderResourceView* color,
                  ID3D11ShaderResourceView* more) {
    ID3D11DeviceContext* context = g_device.context;
    context->OMSetRenderTargets(count, targets, depth);
    D3D11_VIEWPORT viewport{0, 0, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
    context->RSSetViewports(1, &viewport);
    context->PSSetShader(g_effects_shader[pass], nullptr, 0);
    auto read = [&](const EffectsImage& image) { return std::find(targets, targets + count, image.target) != targets + count ? nullptr : image.view; };
    ID3D11ShaderResourceView* sources[kEffectsSources] = {color,
                                                          depth ? nullptr : g_device.depth_resource,
                                                          read(g_effects_shade[0]),
                                                          more,
                                                          read(g_effects_water),
                                                          read(g_effects_behind),
                                                          read(g_effects_behind_depth),
                                                          g_sun_map_view,
                                                          read(g_effects_air[0]),
                                                          read(g_effects_cloud),
                                                          read(g_effects_bounce[0]),
                                                          read(g_effects_plants),
                                                          read(g_ground),
                                                          g_ground_view,
                                                          read(g_relief),
                                                          read(g_heights),
                                                          g_relief_depth_view,
                                                          read(g_effects_flat_depth),
                                                          read(g_effects_relief),
                                                          read(g_effects_exposure),
                                                          read(g_effects_color),
                                                          read(g_effects_far_depth),
                                                          read(g_effects_far_light),
                                                          read(g_effects_open),
                                                          read(g_effects_falls),
                                                          read(g_effects_falls_depth)};
    context->PSSetShaderResources(0, kEffectsSources, sources);
    context->Draw(3, 0);
    ID3D11ShaderResourceView* none[kEffectsSources] = {};
    context->PSSetShaderResources(0, kEffectsSources, none);
}

void effects_pass(EffectsPass pass, const EffectsImage& to, ID3D11ShaderResourceView* color, ID3D11ShaderResourceView* more = nullptr) {
    effects_draw(pass, &to.target, 1, nullptr, to.width, to.height, color, more);
}

void carve_ground() {
    ID3D11DeviceContext* context = g_device.context;
    context->CopyResource(g_effects_flat_depth.texture, g_device.depth);
    if (g_refresh_relief) {
        context->GenerateMips(g_relief.view);
        effects_pass(kHeightPass, g_heights, g_effects_color.view);
        context->GenerateMips(g_heights.view);
    }
    const float none[4] = {};
    context->ClearRenderTargetView(g_effects_relief.target, none);
    if (!(g_effects_parts & settings::kFxGround)) {
        return;
    }
    ID3D11RenderTargetView* targets[2] = {g_device.target_view, g_effects_relief.target};
    context->OMSetDepthStencilState(g_carve_depth, 0);
    context->OMSetBlendState(g_effects_keep_alpha, nullptr, 0xFFFFFFFF);
    effects_draw(kReliefPass, targets, 2, g_device.depth_view, g_effects_color.width, g_effects_color.height, g_effects_color.view, nullptr);
    if (effects_level() == kHighGraphics) {
        ID3D11ShaderResourceView* sources[2] = {g_ground.view, g_ground_view};
        context->VSSetShaderResources(12, 2, sources);
        context->VSSetConstantBuffers(0, 1, &g_effects_constants);
        context->VSSetSamplers(0, 1, &g_device.present_sampler);
        context->VSSetShader(g_stone_shader, nullptr, 0);
        context->PSSetShader(g_effects_shader[kStonePass], nullptr, 0);
        context->PSSetShaderResources(4, 1, &g_effects_water.view);
        context->OMSetDepthStencilState(g_grass_depth, 0);
        context->DrawInstanced(6, kStones, 0, 0);
        ID3D11ShaderResourceView* nothing[2] = {};
        context->VSSetShaderResources(12, 2, nothing);
        context->PSSetShaderResources(4, 1, nothing);
        context->VSSetShader(g_device.present_vertex, nullptr, 0);
    }
    context->OMSetRenderTargets(0, nullptr, nullptr);
    context->OMSetDepthStencilState(nullptr, 0);
    context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
}

void grow_grass() {
    ID3D11DeviceContext* context = g_device.context;
    const float none[4] = {};
    context->ClearRenderTargetView(g_effects_plants.target, none);
    if (!(g_effects_parts & (settings::kFxGrass | settings::kFxFlowers))) {
        return;
    }
    ID3D11RenderTargetView* targets[2] = {g_device.target_view, g_effects_plants.target};
    context->OMSetRenderTargets(2, targets, g_device.depth_view);
    D3D11_VIEWPORT viewport{0, 0, static_cast<float>(g_effects_color.width), static_cast<float>(g_effects_color.height), 0.0f, 1.0f};
    context->RSSetViewports(1, &viewport);
    context->OMSetDepthStencilState(g_grass_depth, 0);
    context->OMSetBlendState(g_effects_keep_alpha, nullptr, 0xFFFFFFFF);
    ID3D11ShaderResourceView* sources[2] = {g_ground.view, g_ground_view};
    context->VSSetShaderResources(12, 2, sources);
    context->VSSetConstantBuffers(0, 1, &g_effects_constants);
    context->VSSetSamplers(0, 1, &g_device.present_sampler);
    context->VSSetShader(g_grass_shader, nullptr, 0);
    context->PSSetShader(g_effects_shader[kGrassPass], nullptr, 0);
    context->DrawInstanced(kBladeCorners, effects_level() == kHighGraphics ? kBlades : kShortBlades, 0, 0);
    ID3D11ShaderResourceView* nothing[2] = {};
    context->VSSetShaderResources(12, 2, nothing);
    context->OMSetRenderTargets(0, nullptr, nullptr);
    context->OMSetDepthStencilState(nullptr, 0);
    context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
    context->VSSetShader(g_device.present_vertex, nullptr, 0);
}

void float_motes(bool shown) {
    ID3D11DeviceContext* context = g_device.context;
    context->OMSetRenderTargets(1, shown ? &g_device.target_view : &g_effects_scene.target, nullptr);
    context->OMSetBlendState(g_mote_blend, nullptr, 0xFFFFFFFF);
    context->VSSetShader(g_mote_shader, nullptr, 0);
    context->PSSetShader(g_effects_shader[shown ? kMoteShownPass : kMotePass], nullptr, 0);
    context->PSSetShaderResources(19, 1, &g_effects_exposure.view);
    ID3D11ShaderResourceView* sources[2] = {g_device.depth_resource, g_sun_map_view};
    context->PSSetShaderResources(1, 1, &sources[0]);
    context->VSSetShaderResources(7, 1, &sources[1]);
    context->VSSetShaderResources(13, 1, &g_ground_view);
    context->VSSetConstantBuffers(0, 1, &g_effects_constants);
    ID3D11SamplerState* present = g_device.present_sampler;
    context->VSSetSamplers(0, 1, &present);
    context->VSSetSamplers(1, 1, &g_sun_sampler);
    D3D11_VIEWPORT viewport{0, 0, static_cast<float>(g_effects_scene.width), static_cast<float>(g_effects_scene.height), 0.0f, 1.0f};
    context->RSSetViewports(1, &viewport);
    context->DrawInstanced(6, kMotes, 0, 0);
    ID3D11ShaderResourceView* nothing = nullptr;
    context->PSSetShaderResources(1, 1, &nothing);
    context->PSSetShaderResources(19, 1, &nothing);
    context->VSSetShaderResources(7, 1, &nothing);
    context->VSSetShaderResources(13, 1, &nothing);
    context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
    context->VSSetShader(g_device.present_vertex, nullptr, 0);
}

void effects_state(const EffectsCamera& camera) {
    EffectsCamera constants = camera;
    constants.size[0] = static_cast<float>(g_effects_color.width);
    constants.size[1] = static_cast<float>(g_effects_color.height);
    constants.size[2] = 1.0f / constants.size[0];
    constants.size[3] = 1.0f / constants.size[1];
    constants.switches[0] = g_effects_water_seen ? 1.0f : 0.0f;
    constants.switches[1] = g_effects_falls_seen ? 1.0f : 0.0f;
    ID3D11DeviceContext* context = g_device.context;
    context->UpdateSubresource(g_effects_constants, 0, nullptr, &constants, 0, 0);
    context->RSSetState(g_device.present_rasterizer);
    context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
    context->OMSetDepthStencilState(nullptr, 0);
    context->IASetInputLayout(nullptr);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->VSSetShader(g_device.present_vertex, nullptr, 0);
    context->PSSetConstantBuffers(0, 1, &g_effects_constants);
    ID3D11SamplerState* samplers[2] = {g_device.present_sampler, g_sun_sampler};
    context->PSSetSamplers(0, 2, samplers);
}

/// With frame generation the small things in the air are drawn over each image at their own place, not guessed from two.
void motes_over(const EffectsCamera& camera) {
    if (generating() && (g_effects_parts & settings::kFxLife) && effects_wanted() && g_sun_ready && prepare_effects()) {
        effects_state(camera);
        float_motes(true);
    }
}

void run_effects(const EffectsCamera& camera, bool between) {
    if (!prepare_effects() || !create_present_pipeline()) {
        return;
    }
    effects_state(camera);
    ID3D11DeviceContext* context = g_device.context;
    bool high = effects_level() == kHighGraphics;
    if (g_effects_falls_seen) {
        context->GenerateMips(g_effects_falls.view);
    }
    if (g_sun_ready) {
        context->CopyResource(g_effects_color.texture, g_device.target);
        carve_ground();
    }
    if (g_sun_ready) {
        grow_grass();
    }
    context->CopyResource(g_effects_color.texture, g_device.target);
    ID3D11ShaderResourceView* picture = g_effects_color.view;
    effects_pass(kDepthPass, g_effects_far_depth, picture);
    context->GenerateMips(g_effects_far_depth.view);
    effects_pass(kOpenPass, g_effects_open, picture);
    effects_pass(kShadePass, g_effects_shade[1], picture);
    effects_pass(kSoftenPass, g_effects_shade[0], picture, g_effects_shade[1].view);
    if (high) {
        effects_pass(kLightPass, g_effects_far_light, picture);
        context->GenerateMips(g_effects_far_light.view);
        effects_pass(kBouncePass, g_effects_bounce[1], picture);
        effects_pass(kBounceSoftenPass, g_effects_bounce[0], picture, g_effects_bounce[1].view);
    }
    effects_pass(kAirPass, g_effects_air[1], picture);
    effects_pass(kAirSoftenPass, g_effects_air[0], picture, g_effects_air[1].view);
    effects_pass(kCloudPass, g_effects_cloud, picture);
    effects_pass(kScenePass, g_effects_scene, picture);
    if (g_sun_ready && (g_effects_parts & settings::kFxLife) && !generating()) {
        float_motes(false);
    }
    const EffectsImage* from = &g_effects_scene;
    for (int i = 0; i < kGlowLevels; i++) {
        effects_pass(kDownPass, g_effects_down[i], from->view);
        from = &g_effects_down[i];
    }
    for (int i = kGlowLevels - 2; i >= 0; i--) {
        effects_pass(kUpPass, g_effects_up[i], from->view, g_effects_down[i].view);
        from = &g_effects_up[i];
    }
    if (!between) {
        bool sudden = g_exposure_frame == 0 || g_frame > g_exposure_frame + 2;
        g_exposure_frame = g_frame;
        const float pace[4] = {sudden ? 1.0f : kAdaptation, sudden ? 1.0f : kAdaptation, sudden ? 1.0f : kAdaptation, sudden ? 1.0f : kAdaptation};
        context->OMSetBlendState(g_adapt_blend, pace, 0xFFFFFFFF);
        effects_pass(kExposurePass, g_effects_exposure, g_effects_scene.view, from->view);
    }
    EffectsImage shown = g_effects_color;
    shown.target = g_device.target_view;
    context->OMSetBlendState(g_effects_keep_alpha, nullptr, 0xFFFFFFFF);
    effects_pass(kFinalPass, shown, g_effects_scene.view, from->view);
}

void finish_world() {
    if (g_effects_done || g_effects_world_runs < kEffectsWorldRuns || !g_device.ready || !(effects_wanted() || generating())) {
        return;
    }
    flush_pending();
    if (g_effects_done) {
        return;
    }
    g_effects_done = true;
    if (effects_wanted()) {
        run_effects(g_effects_camera, false);
        g_effects_before = g_effects_drawn;
        g_effects_before_frame = g_effects_drawn_frame;
        g_effects_drawn = g_effects_camera;
        g_effects_drawn_frame = g_frame;
    }
    if (generating()) {
        keep_world(g_effects_camera);
        motes_over(g_effects_camera);
    }
    if (g_recording) {
        RecordedCommand command;
        command.kind = RecordedCommand::kEffects;
        g_record.commands.push_back(command);
    }
}

// Where the sun stands in each zone: degrees around, degrees above the horizon.
struct ZoneSun {
    uint32_t zone;
    float around;
    float above;
    float ceiling;
};

constexpr ZoneSun kZoneSuns[] = {{101, 290, 40, 0}, {301, 112, 33, 0}, {302, 150, 50, 0}, {303, 112, 33, 0}, {401, 40, 38, 0}, {402, 40, 38, 0}, {102, 40, 48, 0},
                                 {501, 40, 38, 0}, {801, 40, 62, 0}, {1111, 290, 40, 0}, {6101, 40, 50, 0}, {6103, 40, 50, 0}};
constexpr ZoneSun kIndoors = {0, 30, 66, 45};

ZoneSun zone_sun(uint32_t zone) {
    for (const ZoneSun& sun : kZoneSuns) {
        if (sun.zone == zone) {
            return sun;
        }
    }
    return kIndoors;
}

/// Where the eye of the game's camera stands in the world; false when there is no such camera.
bool view_place(Matrix& world_from_eye) {
    // Portraits and other small pictures have cameras too: the one of the world has the field of view that it is drawn with.
    auto used = std::find_if(g_views.begin(), g_views.end(), [](const CameraView& kept) { return std::fabs(1.0f / std::tan(kept.field * 0.008726646f) - g_effects_camera.lens[2]) < 2e-3f * g_effects_camera.lens[2]; });
    if (used == g_views.end()) {
        return false;
    }
    float view[3][4];
    std::memcpy(view, used->view.data(), sizeof view);
    float length = view[2][0] * view[2][0] + view[2][1] * view[2][1] + view[2][2] * view[2][2];
    if (!(length > 0.98f && length < 1.02f)) {
        return false;
    }
    world_from_eye = {};
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            world_from_eye[i][j] = view[j][i];
            world_from_eye[i][3] -= view[j][i] * view[j][3];
        }
    }
    world_from_eye[3][3] = 1.0f;
    return true;
}

void place_sun(EffectsCamera& camera) {
    g_sun_ready = false;
    std::fill(std::begin(camera.hour), std::end(camera.hour), 0.0f);
    std::fill(std::begin(camera.weather), std::end(camera.weather), 0.0f);
    g_effects_parts = settings::graphics_parts();
    camera.parts[0] = g_effects_parts;
    Matrix world_from_eye;
    if (!prepare_effects() || !view_place(world_from_eye)) {
        return;
    }
    uint32_t zone = attraction::mode() == attraction::Mode::None ? disc::current_field() : kAttractionZone + static_cast<uint32_t>(attraction::mode());
    ZoneSun sun = zone_sun(zone);
    sky::Now sky = sun.ceiling > 0.0f ? sky::Now{} : sky::now(zone, sun.around, sun.above);
    if (sky.set) {
        sun.around = sky.light.around;
        sun.above = sky.light.above;
    }
    auto towards = [](float around, float above) -> std::array<float, 3> {
        around *= 0.01745329f;
        above *= 0.01745329f;
        return {std::cos(above) * std::sin(around), std::sin(above), std::cos(above) * std::cos(around)};
    };
    float around = sun.around * 0.01745329f;
    std::array<float, 3> toward = towards(sun.around, sun.above);
    std::array<float, 3> star = sky.set ? towards(sky.light.star_around, sky.light.star_above) : toward;
    camera.hour[0] = sky.light.night;
    camera.hour[1] = sky.light.golden;
    camera.hour[2] = sky.light.strength;
    camera.hour[3] = sky.set ? 1.0f : 0.0f;
    camera.weather[0] = sky.weather.rain;
    camera.weather[1] = sky.weather.snow;
    camera.weather[2] = sky.weather.fog;
    std::array<float, 3> side = {std::cos(around), 0.0f, -std::sin(around)};
    std::array<float, 3> over = {toward[1] * side[2] - toward[2] * side[1], toward[2] * side[0] - toward[0] * side[2], toward[0] * side[1] - toward[1] * side[0]};
    Matrix eye_from_clip = eye_from_clip_of(camera);
    // The ground and the far shadows hardly move: each is drawn again one frame out of a few, unless the camera jumped.
    static float last[6] = {};
    static uint32_t last_zone = 0;
    static uint64_t last_frame = 0;
    float moved = 0.0f;
    float turned = 0.0f;
    for (int i = 0; i < 3; i++) {
        moved += std::fabs(world_from_eye[i][3] - last[i]);
        turned += std::fabs(world_from_eye[i][2] - last[3 + i]);
        last[i] = world_from_eye[i][3];
        last[3 + i] = world_from_eye[i][2];
    }
    bool jumped = moved > 12.0f || turned > 0.25f || zone != last_zone || g_frame > last_frame + 1;
    last_zone = zone;
    last_frame = g_frame;
    g_refresh_ground = jumped || g_frame % kStillFrames == 0;
    g_refresh_relief = jumped || g_frame % kStillFrames == 2;
    g_refresh_far = jumped || g_frame % 2 == 1;
    static EffectsCamera still;
    for (int map = 0; map < 2; map++) {
        float reach = kSunReach[map];
        float ahead = reach * 0.7f;
        float middle[3];
        for (int i = 0; i < 3; i++) {
            middle[i] = world_from_eye[i][3] - world_from_eye[i][2] * ahead;
        }
        auto along = [&middle](const std::array<float, 3>& axis) { return axis[0] * middle[0] + axis[1] * middle[1] + axis[2] * middle[2]; };
        float texel = 2.0f * reach / kSunMapSize;
        float x = std::floor(along(side) / texel) * texel;
        float y = std::floor(along(over) / texel) * texel;
        Matrix sun_from_world{};
        for (int i = 0; i < 3; i++) {
            sun_from_world[0][i] = side[i] / reach;
            sun_from_world[1][i] = over[i] / reach;
            sun_from_world[2][i] = -toward[i] / (2.0f * kSunDepth);
        }
        sun_from_world[0][3] = -x / reach;
        sun_from_world[1][3] = -y / reach;
        sun_from_world[2][3] = along(toward) / (2.0f * kSunDepth) + 0.5f;
        if (sun.ceiling > 0.0f) {
            // Indoors the light hangs under the ceiling.
            float eye = toward[0] * world_from_eye[0][3] + toward[1] * world_from_eye[1][3] + toward[2] * world_from_eye[2][3];
            sun_from_world[2][3] = (eye + sun.ceiling) / (2.0f * kSunDepth);
        }
        sun_from_world[3][3] = 1.0f;
        if (map == 0 || g_refresh_far) {
            std::memcpy(still.sun_from_world[map], sun_from_world.data(), sizeof(Matrix));
        }
        std::memcpy(camera.sun_from_world[map], still.sun_from_world[map], sizeof(Matrix));
        std::memcpy(sun_from_world.data(), still.sun_from_world[map], sizeof(Matrix));
        Matrix sun_from_clip = product(sun_from_world, product(world_from_eye, eye_from_clip));
        g_device.context->UpdateSubresource(g_sun_matrix[map], 0, nullptr, sun_from_clip.data(), 0, 0);
    }
    auto from_above = [&](float (&place)[4], float reach, float ahead, uint32_t pixels, ID3D11Buffer* matrix) {
        float texel = 2.0f * reach / static_cast<float>(pixels);
        float length = std::max(std::hypot(world_from_eye[0][2], world_from_eye[2][2]), 1e-3f);
        place[0] = std::floor((world_from_eye[0][3] - world_from_eye[0][2] / length * ahead) / texel) * texel;
        place[1] = std::floor((world_from_eye[2][3] - world_from_eye[2][2] / length * ahead) / texel) * texel;
        place[2] = reach;
        place[3] = world_from_eye[1][3] - kGroundHeight / 2.0f;
        Matrix above{};
        above[0] = {1.0f / reach, 0.0f, 0.0f, -place[0] / reach};
        above[1] = {0.0f, 0.0f, 1.0f / reach, -place[1] / reach};
        above[2] = {0.0f, 1.0f / kGroundHeight, 0.0f, -place[3] / kGroundHeight};
        above[3] = {0.0f, 0.0f, 0.0f, 1.0f};
        Matrix above_from_clip = product(above, product(world_from_eye, eye_from_clip));
        g_device.context->UpdateSubresource(matrix, 0, nullptr, above_from_clip.data(), 0, 0);
    };
    if (g_refresh_ground) {
        from_above(still.ground, kGroundReach, kGroundReach * 0.6f, kGroundMapSize, g_sun_matrix[2]);
    }
    if (g_refresh_relief) {
        from_above(still.relief, kReliefReach, kReliefReach * 0.85f, kHeightMapSize, g_sun_matrix[3]);
    }
    std::memcpy(camera.ground, still.ground, sizeof camera.ground);
    std::memcpy(camera.relief, still.relief, sizeof camera.relief);
    std::memcpy(camera.world_from_eye, world_from_eye.data(), sizeof(Matrix));
    for (int i = 0; i < 3; i++) {
        camera.sun[i] = toward[i];
        camera.star[i] = star[i];
        camera.eye_place[i] = world_from_eye[i][3];
    }
    static const auto started = std::chrono::steady_clock::now();
    camera.switches[2] = static_cast<float>(zone);
    camera.switches[3] = std::chrono::duration<float>(std::chrono::steady_clock::now() - started).count();
    camera.sun[3] = 1.0f;
    clear_sun();
    g_device.context->UpdateSubresource(g_leaf_constants, 0, nullptr, &camera, 0, 0);
    g_sun_ready = true;
}

void note_projection() {
    const uint32_t* xf = xf_registers();
    auto value = [xf](uint32_t index) {
        float result;
        std::memcpy(&result, &xf[index], sizeof result);
        return result;
    };
    float half_width = value(0x101A);
    float half_height = value(0x101B);
    float center_x = value(0x101D) - kEffectsViewportOffset;
    float center_y = value(0x101E) - kEffectsViewportOffset;
    float c = value(0x1022);
    float e = value(0x1024);
    float f = value(0x1025);
    bool whole = center_x - std::fabs(half_width) <= 1.0f && center_y - std::fabs(half_height) <= 1.0f && center_x + std::fabs(half_width) >= kEfbWidth - 1.0f &&
                 center_y + std::fabs(half_height) >= kPictureHeight - 1.0f;
    g_effects_world = whole && xf[0x1026] == 0 && e != 0.0f && f / e > (attraction::mode() == attraction::Mode::None ? kEffectsWorldFar : kEffectsAttractionFar) && std::fabs(c - kEffectsLayoutScale) > 1e-3f && (f / e > kEffectsWorldFar || c < kEffectsLoadingScale - 0.1f);
    if (!g_effects_world) {
        finish_world();
        return;
    }
    if (g_effects_done) {
        return;
    }
    float scale_x = static_cast<float>(kEfbWidth) / canvas_width();
    float scale_y = static_cast<float>(kEfbHeight) / canvas_height();
    EffectsCamera& camera = g_effects_camera;
    camera.lens[0] = value(0x1020);
    camera.lens[1] = value(0x1021);
    camera.lens[2] = c;
    camera.lens[3] = value(0x1023);
    camera.screen[0] = 2.0f * half_width / kEfbWidth * scale_x;
    camera.screen[1] = (2.0f * center_x / kEfbWidth - 1.0f) * scale_x;
    camera.screen[2] = -2.0f * half_height / kEfbHeight * scale_y;
    camera.screen[3] = (1.0f - 2.0f * center_y / kEfbHeight) * scale_y;
    camera.range[0] = e;
    camera.range[1] = f;
    camera.range[2] = value(0x101C) / kEffectsDepthRange;
    camera.range[3] = (kEffectsDepthRange - value(0x101F)) / kEffectsDepthRange;
    if (g_effects_world_runs++ == 0 && effects_wanted() && g_device.ready) {
        place_sun(camera);
    }
}
