// The images between two frames that wear the better graphics: the game is drawn again where everything stands at that moment,
// without the effects, and the light comes from the two finished frames around it.

enum FramegenPass { kSurfacePass, kMotionPass, kBetweenPass, kFramegenPasses };

constexpr const char* kFramegenEntries[kFramegenPasses] = {"surface_main", "motion_main", "between_main"};
constexpr UINT kFramegenSources = 9;
constexpr UINT kFramegenSlot = 3;

struct FramegenConstants {
    float lens[3][4] = {};
    float screen[3][4] = {};
    float range[3][4] = {};
    float world_from_eye[3][4][4] = {};
    float eye_from_world[3][4][4] = {};
    float size[4] = {};
    float t = 0.5f;
    float unused[3] = {};
};

struct WorldPicture {
    bool valid = false;
    EffectsCamera camera;
    EffectsImage color;
    EffectsImage depth;
};

WorldPicture g_world_before;
WorldPicture g_world_now;
EffectsImage g_motion_places;
EffectsImage g_motion_depths;
ID3D11PixelShader* g_framegen_shader[kFramegenPasses] = {};
ID3D11VertexShader* g_moving_shader = nullptr;
ID3D11VertexShader* g_moving_run_shader = nullptr;
ID3D11InputLayout* g_moving_layout = nullptr;
ID3D11Buffer* g_framegen_buffer = nullptr;
ID3D11Buffer* g_started_buffer = nullptr;
ID3D11Buffer* g_motion_before = nullptr;
bool g_framegen_failed = false;
FramegenConstants g_framegen;

void release_world(WorldPicture& world) {
    release_effects_image(world.color);
    release_effects_image(world.depth);
    world.valid = false;
}

void release_framegen() {
    release_world(g_world_before);
    release_world(g_world_now);
    release_effects_image(g_motion_places);
    release_effects_image(g_motion_depths);
    for (ID3D11PixelShader*& shader : g_framegen_shader) {
        release(shader);
    }
    release(g_moving_shader);
    release(g_moving_run_shader);
    release(g_moving_layout);
    release(g_framegen_buffer);
    release(g_started_buffer);
    release(g_motion_before);
    g_framegen_failed = false;
}

bool generating() {
    return g_recording && !g_framegen_failed && effects_wanted();
}

bool create_framegen() {
    if (g_framegen_buffer) {
        return true;
    }
    ID3D11Device* device = g_device.device;
    auto made = [device](const std::string& source, const char* entry, const char* profile, auto create) {
        ID3DBlob* code = nullptr;
        bool ok = compile(source.c_str(), entry, profile, &code) && create(code->GetBufferPointer(), code->GetBufferSize());
        release(code);
        return ok;
    };
    bool ok = create_present_pipeline() && g_device.moved_shader;
    for (int pass = 0; pass < kFramegenPasses; pass++) {
        ok = ok && made(kFramegenShaderSource, kFramegenEntries[pass], "ps_5_0", [&](const void* code, size_t length) { return SUCCEEDED(device->CreatePixelShader(code, length, nullptr, &g_framegen_shader[pass])); });
    }
    std::vector<D3D11_INPUT_ELEMENT_DESC> elements = screen_elements(true);
    elements.push_back({"BEFORE", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 2, 0, D3D11_INPUT_PER_VERTEX_DATA, 0});
    ok = ok && made(std::string(kShaderSource) + kMovingOutput + kMovingScreenSource, "moving_main", "vs_5_0", [&](const void* code, size_t length) {
        return SUCCEEDED(device->CreateVertexShader(code, length, nullptr, &g_moving_shader)) &&
               SUCCEEDED(device->CreateInputLayout(elements.data(), static_cast<UINT>(elements.size()), code, length, &g_moving_layout));
    });
    ok = ok && made(std::string(kRunSource) + kMovingOutput + kMovingRunSource, "moving_main", "vs_5_0", [&](const void* code, size_t length) { return SUCCEEDED(device->CreateVertexShader(code, length, nullptr, &g_moving_run_shader)); });
    D3D11_BUFFER_DESC buffer{};
    buffer.ByteWidth = kVertexCapacity * sizeof(MovedVertex);
    buffer.Usage = D3D11_USAGE_DYNAMIC;
    buffer.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    buffer.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    ok = ok && SUCCEEDED(device->CreateBuffer(&buffer, nullptr, &g_started_buffer));
    buffer = {};
    buffer.ByteWidth = sizeof(float[kMaxCameras][4][4]);
    buffer.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    ok = ok && SUCCEEDED(device->CreateBuffer(&buffer, nullptr, &g_motion_before));
    buffer.ByteWidth = sizeof(FramegenConstants);
    ok = ok && SUCCEEDED(device->CreateBuffer(&buffer, nullptr, &g_framegen_buffer));
    if (!ok) {
        log::write("video", "the images between two frames are drawn whole: the graphics card refused the shaders that carry the light");
        g_framegen_failed = true;
    }
    return ok;
}

void framegen_pass(FramegenPass pass, const EffectsImage& to, ID3D11RenderTargetView* target, ID3D11BlendState* blend) {
    ID3D11DeviceContext* context = g_device.context;
    context->RSSetState(g_device.present_rasterizer);
    context->OMSetBlendState(blend, nullptr, 0xFFFFFFFF);
    context->OMSetDepthStencilState(nullptr, 0);
    context->IASetInputLayout(nullptr);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->VSSetShader(g_device.present_vertex, nullptr, 0);
    context->PSSetConstantBuffers(kFramegenSlot, 1, &g_framegen_buffer);
    context->PSSetSamplers(0, 1, &g_device.present_sampler);
    context->OMSetRenderTargets(1, &target, nullptr);
    D3D11_VIEWPORT viewport{0, 0, static_cast<float>(to.width), static_cast<float>(to.height), 0.0f, 1.0f};
    context->RSSetViewports(1, &viewport);
    context->PSSetShader(g_framegen_shader[pass], nullptr, 0);
    bool whole = pass == kBetweenPass;
    ID3D11ShaderResourceView* sources[kFramegenSources] = {whole ? g_world_before.color.view : nullptr,
                                                           whole ? g_world_now.color.view : nullptr,
                                                           whole ? g_world_before.depth.view : nullptr,
                                                           whole ? g_world_now.depth.view : nullptr,
                                                           g_device.depth_resource,
                                                           g_motion_places.view,
                                                           g_motion_depths.view,
                                                           g_effects_water_seen ? g_effects_water.view : nullptr,
                                                           g_effects_falls_seen ? g_effects_falls_depth.view : nullptr};
    context->PSSetShaderResources(0, kFramegenSources, sources);
    context->Draw(3, 0);
    ID3D11ShaderResourceView* none[kFramegenSources] = {};
    context->PSSetShaderResources(0, kFramegenSources, none);
}

void surface_depth(const EffectsImage& to) {
    framegen_pass(kSurfacePass, to, to.target, nullptr);
}

/// Keeps the finished world of this frame, before the interface is drawn over it.
void keep_world(const EffectsCamera& camera) {
    if (!create_framegen()) {
        return;
    }
    D3D11_TEXTURE2D_DESC whole{};
    g_device.target->GetDesc(&whole);
    if (!effects_image(g_world_now.color, whole.Width, whole.Height, DXGI_FORMAT_R8G8B8A8_UNORM) || !effects_image(g_world_now.depth, whole.Width, whole.Height, DXGI_FORMAT_R32_FLOAT)) {
        return;
    }
    g_device.context->CopyResource(g_world_now.color.texture, g_device.target);
    surface_depth(g_world_now.depth);
    g_world_now.camera = camera;
    // Without a known camera only the things that the game moves are followed.
    Matrix world_from_eye{};
    if (!view_place(world_from_eye)) {
        world_from_eye = {};
        world_from_eye[0][0] = world_from_eye[1][1] = world_from_eye[2][2] = world_from_eye[3][3] = 1.0f;
    }
    std::memcpy(g_world_now.camera.world_from_eye, world_from_eye.data(), sizeof(Matrix));
    g_world_now.valid = true;
}

void next_world() {
    std::swap(g_world_before, g_world_now);
    g_world_now.valid = false;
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

/// Readies what all the images of this frame share; false when one of the two finished worlds is missing.
bool start_carrying() {
    const EffectsImage& now = g_world_now.color;
    if (!g_world_before.valid || !g_world_now.valid || g_world_before.color.width != now.width || g_world_before.color.height != now.height ||
        !effects_image(g_motion_places, now.width, now.height, DXGI_FORMAT_R16G16B16A16_FLOAT) || !effects_image(g_motion_depths, now.width, now.height, DXGI_FORMAT_R16G16_FLOAT)) {
        return false;
    }
    float motion[kMaxCameras][4][4];
    motion_matrices(0.0f, motion);
    D3D11_MAPPED_SUBRESOURCE mapped;
    if (FAILED(g_device.context->Map(g_started_buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
        return false;
    }
    fill_moved(static_cast<MovedVertex*>(mapped.pData), g_matches, 0.0f, motion);
    g_device.context->Unmap(g_started_buffer, 0);
    g_device.context->UpdateSubresource(g_motion_before, 0, nullptr, motion, 0, 0);
    framegen_camera(0, g_world_before.camera);
    framegen_camera(1, g_world_now.camera);
    g_framegen.size[0] = static_cast<float>(now.width);
    g_framegen.size[1] = static_cast<float>(now.height);
    g_framegen.size[2] = 1.0f / g_framegen.size[0];
    g_framegen.size[3] = 1.0f / g_framegen.size[1];
    return true;
}

void motion_state(bool moved) {
    ID3D11DeviceContext* context = g_device.context;
    ID3D11RenderTargetView* targets[2] = {g_motion_places.target, g_motion_depths.target};
    context->OMSetRenderTargets(2, targets, nullptr);
    context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
    context->OMSetDepthStencilState(nullptr, 0);
    context->PSSetShader(g_framegen_shader[kMotionPass], nullptr, 0);
    context->PSSetConstantBuffers(kFramegenSlot, 1, &g_framegen_buffer);
    ID3D11ShaderResourceView* sources[kFramegenSources - 4] = {g_effects_flat_depth.view};
    context->PSSetShaderResources(4, kFramegenSources - 4, sources);
    if (moved) {
        UINT stride = sizeof(MovedVertex);
        UINT offset = 0;
        context->IASetVertexBuffers(2, 1, &g_started_buffer, &stride, &offset);
        context->IASetInputLayout(g_moving_layout);
        context->VSSetShader(g_moving_shader, nullptr, 0);
        context->VSSetConstantBuffers(2, 1, &g_motion_before);
    }
}

/// The depth of the image is the one the game just drew: first what moved by itself writes where it was and will be.
void start_motion(float t) {
    framegen_camera(2, between_camera(g_world_before.camera, g_world_now.camera, t));
    g_framegen.t = t;
    ID3D11DeviceContext* context = g_device.context;
    context->UpdateSubresource(g_framegen_buffer, 0, nullptr, &g_framegen, 0, 0);
    surface_depth(g_effects_flat_depth);
    const float none[4] = {};
    context->ClearRenderTargetView(g_motion_depths.target, none);
}

/// Then every pixel takes its light from the two frames.
void carry_light(float t) {
    EffectsCamera camera = effects_camera_at(t);
    if (g_sun_ready) {
        effects_state(camera);
        grow_grass();
    }
    framegen_pass(kBetweenPass, g_world_now.color, g_device.target_view, g_effects_keep_alpha);
    motes_over(camera);
}
