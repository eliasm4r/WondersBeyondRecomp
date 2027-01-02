// Frame generation: the world of each in-between image is made from the two finished ones around it, and only what the game
// draws over the world (the interface) is drawn again. The cost of an image then hardly depends on the scene.

enum FramegenPass { kLumaPass, kFlowPass, kMedianPass, kBetweenPass, kFramegenPasses };

constexpr const char* kFramegenEntries[kFramegenPasses] = {"luma_main", "flow_main", "median_main", "between_main"};
constexpr int kFlowLevels = 5;
constexpr uint32_t kFlowCell = 4;
constexpr uint32_t kWidestSearch = 1300;
constexpr UINT kFramegenSources = 6;

struct FramegenConstants {
    float lens[3][4] = {};
    float screen[3][4] = {};
    float range[3][4] = {};
    float world_from_eye[3][4][4] = {};
    float eye_from_world[3][4][4] = {};
    float size[4] = {};
    float texel = 1.0f;
    float top = 0.0f;
    float t = 0.5f;
    float cell = 1.0f;
};

struct WorldPicture {
    bool valid = false;
    bool searched = false;
    EffectsCamera camera;
    EffectsImage color;
    ID3D11Texture2D* depth = nullptr;
    ID3D11ShaderResourceView* depth_view = nullptr;
    EffectsImage luma[kFlowLevels];
};

WorldPicture g_world_before;
WorldPicture g_world_now;
EffectsImage g_flow[2][kFlowLevels];
EffectsImage g_flow_earlier;
ID3D11PixelShader* g_framegen_shader[kFramegenPasses] = {};
ID3D11Buffer* g_framegen_buffer = nullptr;
bool g_framegen_failed = false;
FramegenConstants g_framegen;

void release_world(WorldPicture& world) {
    release_effects_image(world.color);
    release(world.depth_view);
    release(world.depth);
    for (EffectsImage& image : world.luma) {
        release_effects_image(image);
    }
    world.valid = world.searched = false;
}

void release_framegen() {
    release_world(g_world_before);
    release_world(g_world_now);
    for (auto& levels : g_flow) {
        for (EffectsImage& image : levels) {
            release_effects_image(image);
        }
    }
    release_effects_image(g_flow_earlier);
    for (ID3D11PixelShader*& shader : g_framegen_shader) {
        release(shader);
    }
    release(g_framegen_buffer);
    g_framegen_failed = false;
}

bool generating() {
    return g_recording && !g_framegen_failed && settings::generated_rate() > 0;
}

bool create_framegen() {
    if (g_framegen_buffer) {
        return true;
    }
    for (int pass = 0; pass < kFramegenPasses; pass++) {
        ID3DBlob* code = nullptr;
        bool ok = compile(kFramegenShaderSource, kFramegenEntries[pass], "ps_5_0", &code) &&
                  SUCCEEDED(g_device.device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &g_framegen_shader[pass]));
        release(code);
        if (!ok) {
            log::write("video", "frame generation is off: %s was refused", kFramegenEntries[pass]);
            g_framegen_failed = true;
            return false;
        }
    }
    D3D11_BUFFER_DESC constants{};
    constants.ByteWidth = sizeof(FramegenConstants);
    constants.Usage = D3D11_USAGE_DEFAULT;
    constants.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    g_framegen_failed = !create_present_pipeline() || FAILED(g_device.device->CreateBuffer(&constants, nullptr, &g_framegen_buffer));
    return !g_framegen_failed;
}

/// Keeps the finished world of this frame, before the interface is drawn over it.
void keep_world(const EffectsCamera& camera) {
    Matrix world_from_eye;
    if (!view_place(world_from_eye) || !create_framegen()) {
        return;
    }
    D3D11_TEXTURE2D_DESC whole{};
    g_device.target->GetDesc(&whole);
    ID3D11Texture2D* held = g_world_now.depth;
    if (!effects_image(g_world_now.color, whole.Width, whole.Height, DXGI_FORMAT_R8G8B8A8_UNORM) || !same_size(g_device.depth, g_world_now.depth)) {
        return;
    }
    if (g_world_now.depth != held || !g_world_now.depth_view) {
        release(g_world_now.depth_view);
        D3D11_SHADER_RESOURCE_VIEW_DESC view{};
        view.Format = DXGI_FORMAT_R32_FLOAT;
        view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        view.Texture2D.MipLevels = 1;
        if (FAILED(g_device.device->CreateShaderResourceView(g_world_now.depth, &view, &g_world_now.depth_view))) {
            return;
        }
    }
    g_device.context->CopyResource(g_world_now.color.texture, g_device.target);
    g_device.context->CopyResource(g_world_now.depth, g_device.depth);
    g_world_now.camera = camera;
    std::memcpy(g_world_now.camera.world_from_eye, world_from_eye.data(), sizeof(Matrix));
    g_world_now.valid = true;
}

void next_world() {
    std::swap(g_world_before, g_world_now);
    g_world_now.valid = g_world_now.searched = false;
}

void framegen_camera(int slot, const EffectsCamera& camera) {
    std::memcpy(g_framegen.lens[slot], camera.lens, sizeof camera.lens);
    std::memcpy(g_framegen.screen[slot], camera.screen, sizeof camera.screen);
    std::memcpy(g_framegen.range[slot], camera.range, sizeof camera.range);
    std::memcpy(g_framegen.world_from_eye[slot], camera.world_from_eye, sizeof camera.world_from_eye);
    float(&inverse)[4][4] = g_framegen.eye_from_world[slot];
    for (int i = 0; i < 3; i++) {
        inverse[i][3] = 0.0f;
        for (int j = 0; j < 3; j++) {
            inverse[i][j] = camera.world_from_eye[j][i];
            inverse[i][3] -= camera.world_from_eye[j][i] * camera.world_from_eye[j][3];
        }
    }
    inverse[3][3] = 1.0f;
}

void framegen_pass(FramegenPass pass, ID3D11RenderTargetView* target, uint32_t width, uint32_t height, ID3D11ShaderResourceView* before, ID3D11ShaderResourceView* now,
                   ID3D11ShaderResourceView* flow) {
    ID3D11DeviceContext* context = g_device.context;
    context->UpdateSubresource(g_framegen_buffer, 0, nullptr, &g_framegen, 0, 0);
    context->OMSetRenderTargets(1, &target, nullptr);
    D3D11_VIEWPORT viewport{0, 0, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
    context->RSSetViewports(1, &viewport);
    context->PSSetShader(g_framegen_shader[pass], nullptr, 0);
    ID3D11ShaderResourceView* sources[kFramegenSources] = {before, now, g_world_before.depth_view, g_world_now.depth_view, flow, pass == kFlowPass ? g_flow_earlier.view : nullptr};
    context->PSSetShaderResources(0, kFramegenSources, sources);
    context->Draw(3, 0);
    ID3D11ShaderResourceView* none[kFramegenSources] = {};
    context->PSSetShaderResources(0, kFramegenSources, none);
}

void framegen_state() {
    ID3D11DeviceContext* context = g_device.context;
    context->RSSetState(g_device.present_rasterizer);
    context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
    context->OMSetDepthStencilState(nullptr, 0);
    context->IASetInputLayout(nullptr);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->VSSetShader(g_device.present_vertex, nullptr, 0);
    context->PSSetConstantBuffers(0, 1, &g_framegen_buffer);
    context->PSSetSamplers(0, 1, &g_device.present_sampler);
}

uint32_t luma_texel(uint32_t width) {
    return width / 2 <= kWidestSearch ? 2 : 4;
}

bool search_luma(WorldPicture& world) {
    if (world.searched) {
        return true;
    }
    uint32_t first = luma_texel(world.color.width);
    for (int level = 0; level < kFlowLevels; level++) {
        uint32_t texel = first << level;
        if (!effects_image(world.luma[level], world.color.width / texel, world.color.height / texel, DXGI_FORMAT_R16_FLOAT)) {
            return false;
        }
        g_framegen.texel = static_cast<float>(level == 0 ? first : 2);
        g_framegen.top = level == 0 ? 1.0f : 0.0f;
        framegen_pass(kLumaPass, world.luma[level].target, world.luma[level].width, world.luma[level].height, nullptr, level == 0 ? world.color.view : world.luma[level - 1].view, nullptr);
    }
    world.searched = true;
    return true;
}

/// Finds the motion between the two worlds once; false when they cannot be used.
bool find_motion() {
    const EffectsImage& now = g_world_now.color;
    if (!generating() || !g_world_before.valid || !g_world_now.valid || g_world_before.color.width != now.width || g_world_before.color.height != now.height) {
        return false;
    }
    framegen_camera(0, g_world_before.camera);
    framegen_camera(1, g_world_now.camera);
    g_framegen.size[0] = static_cast<float>(now.width);
    g_framegen.size[1] = static_cast<float>(now.height);
    g_framegen.size[2] = 1.0f / g_framegen.size[0];
    g_framegen.size[3] = 1.0f / g_framegen.size[1];
    framegen_state();
    if (!search_luma(g_world_before) || !search_luma(g_world_now)) {
        return false;
    }
    uint32_t first = luma_texel(now.width);
    for (int level = 0; level < kFlowLevels; level++) {
        uint32_t width = (g_world_now.luma[level].width + kFlowCell - 1) / kFlowCell;
        uint32_t height = (g_world_now.luma[level].height + kFlowCell - 1) / kFlowCell;
        if (!effects_image(g_flow[0][level], width, height, DXGI_FORMAT_R16G16B16A16_FLOAT) || !effects_image(g_flow[1][level], width, height, DXGI_FORMAT_R16G16B16A16_FLOAT)) {
            return false;
        }
    }
    if (g_flow_earlier.width != g_flow[1][0].width || g_flow_earlier.height != g_flow[1][0].height) {
        if (!effects_image(g_flow_earlier, g_flow[1][0].width, g_flow[1][0].height, DXGI_FORMAT_R16G16B16A16_FLOAT)) {
            return false;
        }
        const float none[4] = {};
        g_device.context->ClearRenderTargetView(g_flow_earlier.target, none);
    }
    for (int level = kFlowLevels - 1; level >= 0; level--) {
        const EffectsImage& found = g_flow[0][level];
        g_framegen.texel = static_cast<float>(first << level);
        g_framegen.top = level == kFlowLevels - 1 ? 1.0f : 0.0f;
        framegen_pass(kFlowPass, found.target, found.width, found.height, g_world_before.luma[level].view, g_world_now.luma[level].view, level == kFlowLevels - 1 ? nullptr : g_flow[1][level + 1].view);
        framegen_pass(kMedianPass, g_flow[1][level].target, found.width, found.height, nullptr, nullptr, found.view);
    }
    g_device.context->CopyResource(g_flow_earlier.texture, g_flow[1][0].texture);
    g_framegen.cell = static_cast<float>(first * kFlowCell);
    return true;
}

/// Draws the world as it stands at t between the two frames where the game draws, with the depth of the nearer one.
void draw_world_between(float t) {
    framegen_camera(2, between_camera(g_world_before.camera, g_world_now.camera, t));
    g_framegen.t = t;
    framegen_state();
    framegen_pass(kBetweenPass, g_device.target_view, g_world_now.color.width, g_world_now.color.height, g_world_before.color.view, g_world_now.color.view, g_flow[1][0].view);
    g_device.context->CopyResource(g_device.depth, t < 0.5f ? g_world_before.depth : g_world_now.depth);
    motes_over(effects_camera_at(t));
}
