// What the better graphics need to know about the world: shared by the renderers, which draw it each in their own way.
// The renderer gives prepare_effects, clear_sun, clear_falls, clear_water, leaves_ready, set_sun_matrix, set_leaf_camera,
// run_effects, generating, keep_world and motes_over.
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
constexpr uint32_t kEffectsSources = 26;
constexpr uint32_t kReliefMapSize = 4096;
constexpr uint32_t kHeightMapSize = 2048;
constexpr float kReliefReach = 64.0f;
constexpr uint32_t kGroundMapSize = 2048;
constexpr float kGroundReach = 640.0f;
constexpr float kGroundHeight = 1200.0f;
constexpr int kNormalGraphics = 1;
constexpr int kHighGraphics = 2;
constexpr uint32_t kBladeCorners = 15;
constexpr uint32_t kBlades = 4 * 260 * 260;
constexpr uint32_t kShortBlades = 3 * 200 * 200;
constexpr uint32_t kMotes = 3300;
constexpr uint64_t kStillFrames = 4;
constexpr float kAdaptation = 0.06f;
constexpr uint32_t kStones = 2 * 150 * 150;
constexpr int32_t kDecalBias = -5000;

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

bool prepare_effects();
bool effects_wanted();
int effects_level();
void clear_sun();
void clear_falls();
void clear_water();
bool leaves_ready();
void set_sun_matrix(int map, const Matrix& matrix);
void set_leaf_camera(const EffectsCamera& camera);
void run_effects(const EffectsCamera& camera, bool between);
void motes_over(const EffectsCamera& camera);
void keep_world(const EffectsCamera& camera);
bool generating();

uint64_t g_exposure_frame = 0;
EffectsCamera g_effects_drawn;
EffectsCamera g_effects_before;
EffectsCamera g_between_camera;
uint64_t g_effects_drawn_frame = 0;
uint64_t g_effects_before_frame = 0;
bool g_refresh_ground = true;
bool g_refresh_relief = true;
bool g_refresh_far = true;
EffectsCamera g_effects_camera;
int g_extra_pass = kNoExtra;
bool g_effects_world = false;
bool g_effects_done = false;
bool g_effects_failed = false;
bool g_effects_water_clean = false;
bool g_effects_water_seen = false;
bool g_effects_falls_seen = false;
bool g_extra_solid = false;
bool g_extra_decal = false;
bool g_behind_stale = false;
bool g_effects_behind_kept = false;
bool g_sun_ready = false;
// The image being drawn between two frames takes its light from them.
bool g_carrying = false;
uint32_t g_effects_parts = ~0u;
uint64_t g_fog_frame = 0;
uint32_t g_effects_world_runs = 0;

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
    g_between_camera = effects_camera_at(t);
    set_leaf_camera(g_between_camera);
    if (g_carrying) {
        return;
    }
    clear_sun();
    Matrix world_from_eye;
    Matrix sun_from_world;
    std::memcpy(world_from_eye.data(), g_between_camera.world_from_eye, sizeof(Matrix));
    std::memcpy(sun_from_world.data(), g_between_camera.sun_from_world[0], sizeof(Matrix));
    Matrix sun_from_clip = product(sun_from_world, product(world_from_eye, eye_from_clip_of(g_between_camera)));
    set_sun_matrix(0, sun_from_clip);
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

bool other_light() {
    const EffectsCamera& camera = g_effects_camera;
    return camera.hour[3] + camera.weather[0] + camera.weather[1] + camera.weather[2] > 0.0f;
}

Surface surface_of(uint32_t kinds, const Constants& constants, const AlphaTestResult& alpha_test, uint32_t& blend, uint32_t& depth) {
    Surface surface;
    // Over the finished world the game lays a filter with the colors of its own hour, the only solid thing there without fog: it goes when the player chose another light.
    if (g_effects_world && g_effects_done && (blend & 1) == 0 && (((bp_registers()[0xF1] >> 21) & 7) == 0 || disc::current_field() == 801) && other_light()) {
        blend &= ~0x18u;
        depth &= ~0x10u;
    }
    surface.falls = g_effects_world && (kinds & kFallsTexture) != 0;
    surface.water = g_effects_world && !surface.falls && (constants.indirect[0] & 7) != 0;
    // The painted sky of the dream world is the only thing there without fog nor light: pushed to the far end, the effects paint over it.
    uint32_t zone = disc::current_field();
    surface.sky = g_effects_world && (zone / 100 == 6 || zone / 1000 == 6) && ((bp_registers()[0xF1] >> 21) & 7) == 0 && xf_registers()[0x100E] == 0x701 && depth == 0x17;
    // Elsewhere it is the only thing without fog; in these zones a part of it stands nearer than the far hills.
    surface.sky = surface.sky || (g_effects_world && (zone == 302 || zone == 401 || zone == 402) && ((bp_registers()[0xF1] >> 21) & 7) == 0 && (depth & 17) == 17 && (blend & 1) == 0 && g_frame - g_fog_frame < 3 && effects_wanted());
    surface.casts = g_effects_world && !surface.water && !surface.sky && (depth & 1) != 0 && (depth & 16) != 0 && (blend & 1) == 0;
    surface.solid = surface.casts && !alpha_test.can_fail;
    surface.leaves = surface.casts && (kinds & kLeafTexture) != 0;
    // Rails and path edges are laid on the ground with ordinary transparency.
    surface.decal = g_effects_world && !surface.water && !surface.falls && (depth & 1) != 0 && (blend & 1) != 0 && ((blend >> 5) & 0x3F) == (5 | 4 << 3);
    return surface;
}

bool falls_taken(const BatchState& batch) {
    return batch.falls && (g_effects_parts & settings::kFxWater) && g_sun_ready && !g_effects_done && effects_wanted() && prepare_effects();
}

bool extra_wanted(const BatchState& batch, int pass) {
    if (g_carrying && pass != kExtraLeaves && pass != kExtraWater && pass != kExtraFallsDepth) {
        return false;
    }
    if (pass == kExtraFalls || pass == kExtraFallsDepth) {
        if (!falls_taken(batch)) {
            return false;
        }
        g_extra_solid = (batch.blend & 1) == 0;
        if (!g_effects_falls_seen) {
            clear_falls();
            g_effects_falls_seen = true;
        }
        return true;
    }
    if (pass == kExtraLeaves) {
        return batch.leaves && (g_effects_parts & settings::kFxLeaves) && g_sun_ready && !g_effects_done && effects_wanted() && prepare_effects() && leaves_ready();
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
        clear_water();
        g_effects_water_clean = true;
    }
    g_effects_water_seen = true;
    return true;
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
        set_sun_matrix(map, sun_from_clip);
    }
    auto from_above = [&](float (&place)[4], float reach, float ahead, uint32_t pixels, int matrix) {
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
        set_sun_matrix(matrix, above_from_clip);
    };
    if (g_refresh_ground) {
        from_above(still.ground, kGroundReach, kGroundReach * 0.6f, kGroundMapSize, 2);
    }
    if (g_refresh_relief) {
        from_above(still.relief, kReliefReach, kReliefReach * 0.85f, kHeightMapSize, 3);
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
    set_leaf_camera(camera);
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
