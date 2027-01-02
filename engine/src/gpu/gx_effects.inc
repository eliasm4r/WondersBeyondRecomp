#include "gx_effects_world.inc"

struct EffectsImage {
    ID3D11Texture2D* texture = nullptr;
    ID3D11ShaderResourceView* view = nullptr;
    ID3D11RenderTargetView* target = nullptr;
    uint32_t width = 0;
    uint32_t height = 0;
};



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

void effects_draw(EffectsPass pass, ID3D11RenderTargetView* const* targets, UINT count, ID3D11DepthStencilView* depth, uint32_t width, uint32_t height, ID3D11ShaderResourceView* color,
                  ID3D11ShaderResourceView* more);

void keep_behind_water(const BatchState& batch) {
    if (g_extra_pass != kNoExtra || g_effects_done || g_carrying) {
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

void set_sun_matrix(int map, const Matrix& matrix) {
    g_device.context->UpdateSubresource(g_sun_matrix[map], 0, nullptr, matrix.data(), 0, 0);
}

void set_leaf_camera(const EffectsCamera& camera) {
    g_device.context->UpdateSubresource(g_leaf_constants, 0, nullptr, &camera, 0, 0);
}

bool leaves_ready() {
    return g_leaf_shader != nullptr;
}

void clear_falls() {
    const float none[4] = {};
    g_device.context->ClearRenderTargetView(g_effects_falls.target, none);
    g_device.context->ClearRenderTargetView(g_effects_falls_depth.target, none);
}

void clear_water() {
    const float none[4] = {};
    g_device.context->ClearRenderTargetView(g_effects_water.target, none);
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
        if (g_solid_caster) {
            context->PSSetShader(nullptr, nullptr, 0);
        }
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
    ID3D11ShaderResourceView* ground[2] = {g_ground.view, g_ground_view};
    context->PSSetShaderResources(1, 1, &sources[0]);
    context->VSSetShaderResources(7, 1, &sources[1]);
    context->VSSetShaderResources(12, 2, ground);
    context->VSSetConstantBuffers(0, 1, &g_effects_constants);
    ID3D11SamplerState* present = g_device.present_sampler;
    context->VSSetSamplers(0, 1, &present);
    context->VSSetSamplers(1, 1, &g_sun_sampler);
    D3D11_VIEWPORT viewport{0, 0, static_cast<float>(g_effects_scene.width), static_cast<float>(g_effects_scene.height), 0.0f, 1.0f};
    context->RSSetViewports(1, &viewport);
    context->DrawInstanced(6, kMotes, 0, 0);
    ID3D11ShaderResourceView* nothing = nullptr;
    ID3D11ShaderResourceView* none[2] = {};
    context->PSSetShaderResources(1, 1, &nothing);
    context->PSSetShaderResources(19, 1, &nothing);
    context->VSSetShaderResources(7, 1, &nothing);
    context->VSSetShaderResources(12, 2, none);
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
    draw_waiting();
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
