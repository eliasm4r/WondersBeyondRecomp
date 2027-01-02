#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <vector>

#include "addresses.h"
#include "attractions.h"
#include "coop_menu.h"
#include "coop_steps.h"
#include "coop_world.h"
#include "modifiers.h"
#include "prompts.h"
#include "puppets.h"
#include "swim_animations.h"
#include "wp/audio.h"
#include "wp/control_names.h"
#include "wp/cpu.h"
#include "wp/game.h"
#include "wp/gx.h"
#include "wp/gx_render.h"
#include "wp/hle_audio.h"
#include "wp/hint.h"
#include "wp/disc.h"
#include "wp/frame_pacing.h"
#include "wp/free_camera.h"
#include "wp/gamepad.h"
#include "wp/input.h"
#include "wp/keymap.h"
#include "wp/log.h"
#include "wp/memory.h"
#include "wp/padmap.h"
#include "wp/photo_mode.h"
#include "wp/runtime.h"
#include "wp/settings.h"
#include "wp/touch.h"
#include "wp/video.h"
#include "wp/wiimote.h"
#include "lookup.h"

namespace wp::game {

namespace {

using namespace address;
constexpr Description kDescription = {
    "PokePark 2: Wonders Beyond",
    "WondersBeyondRecomp",
    "pokepark2",
    "game/extracted",
    WP_OWN_FOLDER "/nand",
    "game/settings.ini",
    "game/textures",
    true,
    "1569649565127409705",
    "eliasm4r/WondersBeyondRecomp",
};

// nsNile::nsSequence::SequencerBoot (vtable 0x80453800), state at +4. The game plays Strap (scene 1), which
// also loads the save and the common data, then CheckData (scene 3) when the save is not ready, then
// Hold (scene 2, how to hold the Wii Remote), and returns 2 to go on to the title.
constexpr uint32_t kNotStarted = 0xFFFFFFFF;
constexpr uint32_t kSceneStrap = 1;
constexpr uint32_t kSceneHold = 2;
constexpr uint32_t kSceneCheckData = 3;
constexpr uint32_t kStay = 0xFFFFFFFF;
constexpr uint32_t kToTitle = 2;
constexpr uint32_t kParkPrepared = 2;
constexpr uint32_t kAlarmPeriod = 0x38;
constexpr uint32_t kAlarmPending = 0x40;
constexpr uint32_t kApplyAlarmPeriod = 0x8000efa0;
constexpr uint64_t kBootSpeed = 4;

bool g_boot_fast = false;

bool boot_speedup() {
    static const bool wanted = [] {
        const char* value = std::getenv("WP_BOOT_SPEEDUP");
        return !value || *value != '0';
    }();
    return wanted;
}

uint64_t read_u64(uint32_t address) {
    return (static_cast<uint64_t>(rd32(address)) << 32) | rd32(address + 4);
}

void write_u64(uint32_t address, uint64_t value) {
    wr32(address, static_cast<uint32_t>(value >> 32));
    wr32(address + 4, static_cast<uint32_t>(value));
}

void pace_boot(Cpu& c, bool fast) {
    static uint64_t normal = 0;
    uint64_t period = read_u64(kInputAlarm + kAlarmPeriod);
    if (fast && normal == 0) {
        normal = period;
        log::write("boot", "park data ready, hidden screens run %llu times faster", static_cast<unsigned long long>(kBootSpeed));
    }
    if (normal == 0) {
        return;
    }
    uint64_t wanted = fast ? normal / kBootSpeed : normal;
    if (period != wanted) {
        write_u64(kInputAlarm + kAlarmPending, wanted);
        uint32_t saved = c.r[3];
        c.r[3] = kInputAlarm;
        call(c, kApplyAlarmPeriod);
        c.r[3] = saved;
    }
    if (!fast) {
        normal = 0;
    }
}

// Strap and Hold also set up the save, the common data and the sound the title needs, so they still run,
// hidden and confirmed by themselves. CheckData is left as is: it can ask about the save.
void start_scene(Cpu& c, uint32_t self, uint32_t scene) {
    bool hidden = scene != kSceneCheckData;
    g_boot_fast = hidden && boot_speedup();
    gx::set_screen_hidden(hidden);
    input::set_auto_confirm(hidden);
    wr32(self + 4, scene);
    c.r[3] = self;
    c.r[4] = scene;
    call(c, kStartScene);
}

// The same sequence as the game's, with Strap and Hold never shown.
void boot_sequence(Cpu& c) {
    uint32_t self = c.r[3];
    uint32_t state = rd32(self + 4);
    pace_boot(c, g_boot_fast && (state != kSceneStrap || rd32(kParkPrepareState) == kParkPrepared));
    if (state == kNotStarted) {
        start_scene(c, self, kSceneStrap);
        c.r[3] = kStay;
        return;
    }
    call(c, kSceneFinished);
    if (c.r[3] != 1) {
        c.r[3] = kStay;
        return;
    }
    if (state == kSceneHold) {
        gx::set_screen_hidden(false);
        input::set_auto_confirm(false);
        g_boot_fast = false;
        pace_boot(c, false);
        log::write("boot", "title");
        c.r[3] = kToTitle;
        return;
    }
    uint32_t next = kSceneHold;
    if (state == kSceneStrap) {
        call(c, kSaveReady);
        next = c.r[3] == 1 ? kSceneHold : kSceneCheckData;
    }
    log::write("boot", "scene %u", next);
    start_scene(c, self, next);
    c.r[3] = kStay;
}

}

const Description& description() {
    return kDescription;
}

// The main loop is paced by two periodic alarms (docs/NOTES.md, "Frame pacing"): input at 60 Hz and frames at
// 30 Hz, and it runs one logic step per input tick. Giving the frame alarm the input period renders every step.
// The loop applies a pending period by itself (0x8000efa0). Movies advance one picture per rendered frame, so they
// keep 30 fps while their file is being streamed.
void disc_mounted() {
    swim::build();
}

void retrace() {
    next_lookup_retrace();
    constexpr uint32_t kPeriod = 0x38;
    constexpr uint32_t kPendingPeriod = 0x40;
    constexpr uint32_t kRunning = 0x6C;
    if (rd8(kInputAlarm + kRunning) == 0 || rd8(kFrameAlarm + kRunning) == 0) {
        return;
    }
    auto read64 = [](uint32_t address) { return (static_cast<uint64_t>(rd32(address)) << 32) | rd32(address + 4); };
    auto write64 = [](uint32_t address, uint64_t value) {
        wr32(address, static_cast<uint32_t>(value >> 32));
        wr32(address + 4, static_cast<uint32_t>(value));
    };
    bool movie = disc::seconds_since_read("/Movie/") < 0.5;
    uint64_t period = read64(kFrameAlarm + kPeriod);
    uint64_t pending = read64(kFrameAlarm + kPendingPeriod);
    pacing::AlarmPeriods wanted = pacing::frame_alarm(read64(kInputAlarm + kPeriod), period, pending, settings::game_rate(), movie);
    if (wanted.period != period) {
        write64(kFrameAlarm + kPeriod, wanted.period);
    }
    if (wanted.pending != pending) {
        write64(kFrameAlarm + kPendingPeriod, wanted.pending);
    }
}

void keep_remote_connected(Cpu& c) {
    static uint32_t told = 0;
    if (c.r[3] < 32 && !(told & (1u << c.r[3]))) {
        told |= 1u << c.r[3];
        log::write("input", "kept Wii Remote %u connected when the game asked to drop it", c.r[3] + 1);
    }
    c.r[3] = 0;
}

HleFunction replacement(const char* name) {
    if (std::strcmp(name, "WPADDisconnect") == 0) {
        return keep_remote_connected;
    }
    return std::strcmp(name, "SequencerBootUpdate") == 0 ? boot_sequence : nullptr;
}

namespace {

constexpr uint32_t kCameraEye = 0x0c;
constexpr uint32_t kCameraShownEye = 0x18;
constexpr uint32_t kCameraTarget = 0x28;
// The game has its own pause, asked for by what opens over the world. The cameras are then no longer moved.
constexpr uint32_t kWorldState = 0xffff8288;
constexpr uint32_t kWorldRuns = 3;
constexpr uint32_t kMenuPause = 0;
constexpr uint32_t kStepCameras = 0x8001efd0;
constexpr uint32_t kCameraAngle = 0x3c;
constexpr uint32_t kCameraMatrix = 0x48;
constexpr uint32_t kCameraWidth = 0x78;
constexpr uint32_t kCameraHeight = 0x8c;
constexpr uint32_t kFollowHandle = 0x8001a610;
constexpr uint32_t kFollowFrame = 0x40;
constexpr uint32_t kGroundProbe = 0x800277b0;
constexpr float kTargetHeight = 4.1f;
constexpr float kEyeClearance = 1.5f;
constexpr float kProbeAbove = 3.0f;
constexpr float kWallClearance = 1.0f;
constexpr float kSlopeReach = 40.0f;
constexpr float kNearestEye = 2.0f;
constexpr float kReachRate = 3.0f;
constexpr float kHeightRate = 10.0f;
constexpr float kFloorRiseRate = 16.0f;
constexpr float kFloorFallRate = 8.0f;
constexpr auto kCameraIdle = std::chrono::milliseconds(500);
constexpr float kCameraStepSeconds = 1.0f / 59.94f;
constexpr auto kPlaceLogPeriod = std::chrono::seconds(2);

void write_vector(uint32_t address, const float value[3]) {
    for (uint32_t i = 0; i < 3; i++) {
        wrf32(address + 4 * i, value[i]);
    }
}

bool same_vector(uint32_t address, const float value[3]) {
    return rdf32(address) == value[0] && rdf32(address + 4) == value[1] && rdf32(address + 8) == value[2];
}

bool followed_position(Cpu& c, uint32_t camera, float out[3]) {
    uint32_t stack = c.r[1];
    uint32_t saved_r3 = c.r[3];
    double saved_f1 = c.f[1];
    uint32_t frame = stack - kFollowFrame;
    wr32(frame, stack);
    c.r[1] = frame;
    uint32_t handle = frame + 0x10;
    c.r[3] = handle;
    c.r[4] = camera;
    c.r[5] = 0xFFFFFFFF;
    call(c, kFollowHandle);
    c.r[3] = handle;
    call(c, kFollowMissing);
    bool found = c.r[3] == 0;
    if (found) {
        c.r[3] = handle;
        call(c, kFollowPosition);
        for (uint32_t i = 0; i < 3; i++) {
            out[i] = rdf32(c.r[3] + 4 * i);
        }
    }
    c.r[3] = handle;
    c.r[4] = 0xFFFFFFFF;
    call(c, kFollowRelease);
    c.r[1] = stack;
    c.r[3] = saved_r3;
    c.f[1] = saved_f1;
    return found;
}

// The game's own camera asks the field collision whether there is ground in a vertical span (`0x800277b0`: point,
// reach above, reach below); the point it met is then read from the collision manager. The collision only covers
// where one can walk: past its edge the free camera stays above the height of the followed character's feet, or above
// the slope from those feet to the last ground found on the way to the eye when that is higher.
bool ground_under(Cpu& c, const float point[3], float above, float below, float& ground) {
    uint32_t stack = c.r[1];
    uint32_t saved_r3 = c.r[3];
    double saved_f1 = c.f[1];
    double saved_f2 = c.f[2];
    uint32_t frame = stack - kFollowFrame;
    wr32(frame, stack);
    c.r[1] = frame;
    uint32_t vector = frame + 0x10;
    write_vector(vector, point);
    c.r[3] = vector;
    c.f[1] = above;
    c.f[2] = below;
    call(c, kGroundProbe);
    bool found = c.r[3] != 0;
    if (found) {
        call(c, kFieldCollision);
        call(c, kCollisionPoint);
        ground = rdf32(c.r[3] + 4);
    }
    c.r[1] = stack;
    c.r[3] = saved_r3;
    c.f[1] = saved_f1;
    c.f[2] = saved_f2;
    return found;
}

// The same collision, asked along any segment (`0x8012dd40`: manager, start, start, extent, 1, 0, 0, 0). What stands
// between the target and the eye brings the eye in front of it; the eye then eases back out.
bool collision_between(Cpu& c, const float start[3], const float extent[3], float met[3]) {
    uint32_t stack = c.r[1];
    uint32_t saved_r3 = c.r[3];
    double saved_f1 = c.f[1];
    uint32_t frame = stack - kFollowFrame;
    wr32(frame, stack);
    c.r[1] = frame;
    write_vector(frame + 0x10, start);
    write_vector(frame + 0x20, extent);
    call(c, kFieldCollision);
    c.r[4] = frame + 0x10;
    c.r[5] = frame + 0x10;
    c.r[6] = frame + 0x20;
    c.r[7] = 1;
    c.r[8] = 0;
    c.r[9] = 0;
    c.r[10] = 0;
    call(c, kCollisionSegment);
    bool found = c.r[3] != 0;
    if (found) {
        call(c, kFieldCollision);
        call(c, kCollisionPoint);
        for (uint32_t i = 0; i < 3; i++) {
            met[i] = rdf32(c.r[3] + 4 * i);
        }
    }
    c.r[1] = stack;
    c.r[3] = saved_r3;
    c.f[1] = saved_f1;
    return found;
}

constexpr float kFlySpeed = 20.0f;
constexpr float kFlyFast = 4.0f;
constexpr float kFlyPitch = 1.5f;
constexpr float kFlyLowest = -70.0f;
constexpr float kFlyNewPlace = 40.0f;
constexpr uint32_t kCameraFollowed = 0xb8;
constexpr uint32_t kNobodyFollowed = 0xFFFFFFFF;

uint32_t g_flown_camera = 0;

void lean(uint32_t matrix);

void camera_view(Cpu& c, HleFunction original) {
    uint32_t camera = c.r[3];
    if (camera == 0 || camera != g_flown_camera || !free_camera::flying()) {
        original(c);
        return;
    }
    uint32_t drawn = c.r[4];
    uint32_t followed = rd32(camera + kCameraFollowed);
    wr32(camera + kCameraFollowed, kNobodyFollowed);
    original(c);
    wr32(camera + kCameraFollowed, followed);
    lean(camera + kCameraMatrix);
    if (drawn != 0 && rd32(drawn) != 0) {
        lean(rd32(drawn));
    }
}

constexpr int kKeyShift = 0x10;
constexpr int kKeyRise = 0x20;
constexpr int kKeySink = 'C';

bool typed(int key) {
    return video::window_focused() && video::key_down(key);
}

float fly_key(keymap::Action action) {
    for (int code : input::bindings().of(action)) {
        if (code > 0 && code < 0x100 && typed(code)) {
            return 1.0f;
        }
    }
    return 0.0f;
}

void fly(Cpu& c, uint32_t camera, bool start, float mouse_x, float mouse_y, float seconds, float eye[3], float target[3]) {
    static float yaw = 0.0f;
    static float pitch = 0.0f;
    photo_mode::Lens lens = photo_mode::lens();
    mouse_x /= std::max(lens.zoom, 1.0f);
    mouse_y /= std::max(lens.zoom, 1.0f);
    if (start) {
        float look[3];
        for (uint32_t i = 0; i < 3; i++) {
            eye[i] = rdf32(camera + kCameraEye + 4 * i);
            look[i] = rdf32(camera + kCameraTarget + 4 * i) - eye[i];
        }
        free_camera::View view = free_camera::from_offset(look[0], look[1], look[2]);
        yaw = view.yaw;
        pitch = view.elevation;
        log::write("camera", "fly from %.0f %.0f %.0f", eye[0], eye[1], eye[2]);
    }
    float stick_x = 0.0f;
    float stick_y = 0.0f;
    gamepad::camera_stick(stick_x, stick_y);
    free_camera::Turn turn = free_camera::turn(mouse_x, mouse_y, stick_x, stick_y, seconds, free_camera::current());
    yaw = free_camera::wrap(yaw + turn.yaw);
    pitch = std::clamp(pitch - turn.pitch, -kFlyPitch, kFlyPitch);
    float forward[3];
    free_camera::to_offset({yaw, pitch, 1.0f}, forward);
    float right[3] = {-std::cos(yaw), 0.0f, std::sin(yaw)};
    float pad_along = 0.0f;
    float pad_side = 0.0f;
    float pad_rise = 0.0f;
    bool pad_fast = false;
    gamepad::fly_controls(pad_along, pad_side, pad_rise, pad_fast);
    touch::State fingers = touch::poll(false);
    photo_mode::step(seconds, fingers.buttons);
    pad_along -= fingers.stick_y;
    pad_side += fingers.stick_x;
    pad_rise += ((fingers.buttons & input::kButtonA) ? 1.0f : 0.0f) - ((fingers.buttons & input::kButtonB) ? 1.0f : 0.0f);
    pad_fast = pad_fast || (fingers.buttons & input::kButtonTwo) != 0;
    float along = std::clamp(fly_key(keymap::Action::Up) - fly_key(keymap::Action::Down) + pad_along, -1.0f, 1.0f);
    float side = std::clamp(fly_key(keymap::Action::Right) - fly_key(keymap::Action::Left) + pad_side, -1.0f, 1.0f);
    float rise = std::clamp((typed(kKeyRise) ? 1.0f : 0.0f) - (typed(kKeySink) ? 1.0f : 0.0f) + pad_rise, -1.0f, 1.0f);
    float step = kFlySpeed * seconds * (typed(kKeyShift) || pad_fast ? kFlyFast : 1.0f);
    for (int i = 0; i < 3; i++) {
        eye[i] += (forward[i] * along + right[i] * side + (i == 1 ? rise : 0.0f)) * step;
    }
    float ground = 0.0f;
    if (ground_under(c, eye, step + kEyeClearance, kEyeClearance, ground)) {
        eye[1] = std::max(eye[1], ground + kEyeClearance);
    }
    eye[1] = std::max(eye[1], kFlyLowest);
    for (int i = 0; i < 3; i++) {
        target[i] = eye[i] + forward[i];
    }
}

// The zoom of the photo mode: the angle for what the game leaves out of the picture, and the two sizes of its projection.
void fit_lens(uint32_t camera) {
    constexpr uint32_t kPlaces[3] = {kCameraAngle, kCameraWidth, kCameraHeight};
    static uint32_t fitted = 0;
    static float kept[3] = {};
    if (fitted != 0 && (fitted != camera || !photo_mode::on())) {
        for (int i = 0; i < 3; i++) {
            wrf32(fitted + kPlaces[i], kept[i]);
        }
        fitted = 0;
    }
    if (!photo_mode::on()) {
        return;
    }
    if (fitted == 0) {
        fitted = camera;
        for (int i = 0; i < 3; i++) {
            kept[i] = rdf32(camera + kPlaces[i]);
        }
    }
    float zoom = photo_mode::lens().zoom;
    constexpr float kHalfDegree = 3.14159265f / 360.0f;
    wrf32(camera + kCameraAngle, std::atan(std::tan(kept[0] * kHalfDegree) / zoom) / kHalfDegree);
    wrf32(camera + kCameraWidth, kept[1] * zoom);
    wrf32(camera + kCameraHeight, kept[2] * zoom);
}

// Leans the picture: turns the first two rows of a camera's matrix.
void lean(uint32_t matrix) {
    float tilt = photo_mode::lens().tilt * 3.14159265f / 180.0f;
    if (tilt == 0.0f) {
        return;
    }
    float s = std::sin(tilt);
    float k = std::cos(tilt);
    for (uint32_t i = matrix; i < matrix + 16; i += 4) {
        float x = rdf32(i);
        float y = rdf32(i + 16);
        wrf32(i, k * x - s * y);
        wrf32(i + 16, s * x + k * y);
    }
}

void photo_frame(Cpu& c) {
    static bool paused = false;
    uint32_t state = c.r[13] + kWorldState;
    if (photo_mode::on() && (!in_park() || coop_waiting() || coop_in_scene() || (!paused && rd32(state) != kWorldRuns))) {
        photo_mode::refuse();
    }
    if (paused == photo_mode::on() && !paused) {
        return;
    }
    uint32_t r3 = c.r[3];
    uint32_t r4 = c.r[4];
    if (paused != photo_mode::on()) {
        paused = !paused;
        c.r[3] = kMenuPause;
        c.r[4] = 0;
        call(c, paused ? kPauseWorld : kResumeWorld);
    }
    if (paused) {
        call(c, kCameraManager);
        call(c, kStepCameras);
    }
    c.r[3] = r3;
    c.r[4] = r4;
}

// The main loop passes here every frame, even while the world is paused.
void frame_step(Cpu& c, HleFunction original) {
    photo_frame(c);
    original(c);
}

// A story script can call a Pokemon the zone did not load; the game would use the missing one and crash.
void pokemon_appear(Cpu& c, HleFunction original) {
    constexpr uint32_t kNoPokemon = 0xffffffffu;
    if (c.r[4] == kNoPokemon) {
        log::write("game", "a story script calls a Pokemon that is not in the zone");
        return;
    }
    original(c);
}

void pad_pressed(Cpu& c, HleFunction original) {
    constexpr uint32_t kActionTalk = 1;
    bool talk = c.lr == kActionPressed && c.r[30] == kActionTalk;
    uint32_t target = c.r[31];
    original(c);
    if (talk) {
        constexpr uint32_t kObjectManager = 0xffffc9d0;
        constexpr uint32_t kObjectSpecies = 0xa;
        bool pressed = c.r[3] != 0;
        Cpu kept = c;
        c.r[3] = rd32(c.r[13] + kObjectManager);
        c.r[4] = target;
        call(c, kFindObject);
        uint32_t species = c.r[3] != 0 ? rd16(c.r[3] + kObjectSpecies) : 0;
        c = kept;
        c.r[3] = coop_talk_pressed(target, species, pressed);
    }
}

void kpad_read_counted(Cpu& c, HleFunction original) {
    uint32_t channel = c.r[3];
    kpad_read(c, original);
    wiimote::game_read(channel);
}

void field_camera(Cpu& c, HleFunction original) {
    static free_camera::Orbit orbit;
    static uint32_t owner = 0;
    static bool wrote = false;
    static float game_eye[3];
    static float game_target[3];
    static float our_eye[3];
    static float our_target[3];
    static float height = 0.0f;
    static std::chrono::steady_clock::time_point last;
    uint32_t camera = c.r[3];
    auto now = std::chrono::steady_clock::now();
    note_field_camera(camera);
    bool fresh = camera != owner || now - last > kCameraIdle;
    if (wrote && !fresh && same_vector(camera + kCameraEye, our_eye) && same_vector(camera + kCameraTarget, our_target)) {
        write_vector(camera + kCameraEye, game_eye);
        write_vector(camera + kCameraShownEye, game_eye);
        write_vector(camera + kCameraTarget, game_target);
    }
    wrote = false;
    original(c);
    static std::chrono::steady_clock::time_point logged;
    if (now - logged >= kPlaceLogPeriod) {
        logged = now;
        log::write("place", "camera target %.0f %.0f %.0f", rdf32(camera + kCameraTarget), rdf32(camera + kCameraTarget + 4), rdf32(camera + kCameraTarget + 8));
    }
    free_camera::Settings settings = free_camera::current();
    float mouse_x = 0.0f;
    float mouse_y = 0.0f;
    free_camera::take_mouse(mouse_x, mouse_y);
    bool recenter = free_camera::take_recenter();
    static bool flew = false;
    fit_lens(camera);
    if (free_camera::flying()) {
        float moved = 0.0f;
        for (uint32_t i = 0; i < 3; i++) {
            float target = rdf32(camera + kCameraTarget + 4 * i);
            moved += (target - game_target[i]) * (target - game_target[i]);
            game_eye[i] = rdf32(camera + kCameraEye + 4 * i);
            game_target[i] = target;
        }
        bool start = !flew || (camera != owner && moved > kFlyNewPlace * kFlyNewPlace);
        fly(c, camera, start, mouse_x, mouse_y, start ? 0.0f : kCameraStepSeconds, our_eye, our_target);
        flew = true;
        owner = camera;
        last = now;
        write_vector(camera + kCameraEye, our_eye);
        write_vector(camera + kCameraShownEye, our_eye);
        write_vector(camera + kCameraTarget, our_target);
        wrote = true;
        g_flown_camera = camera;
        free_camera::note_driving();
        return;
    }
    flew = false;
    g_flown_camera = 0;
    if (!settings.enabled) {
        owner = 0;
        return;
    }
    float seconds = fresh ? 0.0f : kCameraStepSeconds;
    float offset[3];
    for (uint32_t i = 0; i < 3; i++) {
        game_eye[i] = rdf32(camera + kCameraEye + 4 * i);
        game_target[i] = rdf32(camera + kCameraTarget + 4 * i);
        offset[i] = game_eye[i] - game_target[i];
        our_target[i] = game_target[i];
    }
    float follow[3];
    bool following = followed_position(c, camera, follow);
    if (following) {
        float wanted = follow[1] + kTargetHeight;
        if (fresh || std::fabs(wanted - height) > 40.0f) {
            height = wanted;
        }
        height += (wanted - height) * std::min(1.0f, seconds * kHeightRate);
        our_target[0] = follow[0];
        our_target[1] = height;
        our_target[2] = follow[2];
    }
    if (fresh) {
        orbit.reset();
    }
    owner = camera;
    last = now;
    float stick_x = 0.0f;
    float stick_y = 0.0f;
    gamepad::camera_stick(stick_x, stick_y);
    uint32_t shown = shown_camera(c);
    if (shown != 0 && shown != camera) {
        mouse_x = 0.0f;
        mouse_y = 0.0f;
        stick_x = 0.0f;
        stick_y = 0.0f;
    }
    free_camera::Turn turn = free_camera::turn(mouse_x, mouse_y, stick_x, stick_y, seconds, settings);
    float out[3];
    orbit.update(offset, our_target, turn, recenter, seconds, out);
    for (int i = 0; i < 3; i++) {
        our_eye[i] = our_target[i] + out[i];
    }
    float ground = 0.0f;
    float above = std::max(0.0f, our_target[1] - our_eye[1]) + kProbeAbove;
    bool grounded = ground_under(c, our_eye, above, kEyeClearance, ground);
    if (!grounded && following) {
        ground = follow[1];
        grounded = true;
        for (float part : {0.75f, 0.5f, 0.25f}) {
            float nearer[3] = {our_target[0] + out[0] * part, our_eye[1], our_target[2] + out[2] * part};
            float known = 0.0f;
            if (ground_under(c, nearer, above, kSlopeReach, known)) {
                ground = std::max({ground, known, follow[1] + (known - follow[1]) / part});
                break;
            }
        }
    }
    float free_height = our_eye[1] - our_target[1];
    float lowest = grounded ? ground + kEyeClearance : our_eye[1];
    our_eye[1] = std::max(our_eye[1], lowest);
    static float reach = 1.0f;
    float extent[3];
    float length = 0.0f;
    for (int i = 0; i < 3; i++) {
        extent[i] = our_eye[i] - our_target[i];
        length += extent[i] * extent[i];
    }
    length = std::sqrt(length);
    float allowed = 1.0f;
    float met[3];
    if (length > kNearestEye) {
        float longer = (length + kWallClearance) / length;
        float probe[3] = {extent[0] * longer, extent[1] * longer, extent[2] * longer};
        if (collision_between(c, our_target, probe, met)) {
            float to_met = std::sqrt((met[0] - our_target[0]) * (met[0] - our_target[0]) + (met[1] - our_target[1]) * (met[1] - our_target[1]) +
                                     (met[2] - our_target[2]) * (met[2] - our_target[2]));
            allowed = std::clamp((to_met - kWallClearance) / length, kNearestEye / length, 1.0f);
        }
    }
    reach = fresh ? allowed : std::min(allowed, reach + seconds * kReachRate);
    for (int i = 0; i < 3; i++) {
        our_eye[i] = our_target[i] + extent[i] * reach;
    }
    if (reach < 1.0f && ground_under(c, our_eye, above, kEyeClearance, ground)) {
        lowest = ground + kEyeClearance;
    }
    static float floor = 0.0f;
    floor = fresh ? lowest : floor + (lowest - floor) * std::min(1.0f, seconds * (lowest > floor ? kFloorRiseRate : kFloorFallRate));
    our_eye[1] = our_target[1] + free_height * reach;
    if (floor > our_eye[1]) {
        our_eye[1] = floor;
        if (turn.pitch < 0.0f) {
            orbit.rest_on(our_eye[0] - our_target[0], our_eye[1] - our_target[1], our_eye[2] - our_target[2]);
        }
    }
    write_vector(camera + kCameraEye, our_eye);
    write_vector(camera + kCameraShownEye, our_eye);
    write_vector(camera + kCameraTarget, our_target);
    wrote = true;
    free_camera::note_driving();
}

}

namespace {

constexpr uint32_t kDeferredFree = 0x8000e0b0;
constexpr uint32_t kFreeSlot = 0x1f8;
constexpr uint32_t kFreePending = 0x1fc;
constexpr uint32_t kNoSlot = 0xFFFFFFFF;
constexpr uint32_t kHeapStride = 0x3c;
constexpr uint32_t kHeapFreeList = 0xc;
constexpr uint32_t kBlockNext = 0x8;
constexpr uint32_t kMaxHeapBlocks = 10000;
constexpr auto kTokenWait = std::chrono::milliseconds(500);
constexpr uint32_t kExternalInterrupts = 0x8000;

struct LateFree {
    uint32_t pool;
    uint32_t pointer;
};

std::vector<LateFree> g_late_frees;

bool frees_pending(uint32_t pool) {
    return rd32(pool + kFreePending) != kNoSlot;
}

bool heap_block(uint32_t block) {
    return (block & 3) == 0 && !slow_address(block) && (block & kAddressMask) + kBlockNext + 4 <= kPhysicalSize;
}

uint32_t largest_free(uint32_t heap) {
    uint32_t largest = 0;
    uint32_t blocks = 0;
    uint32_t previous = heap;
    for (uint32_t block = rd32(heap + kHeapFreeList); block != 0 && blocks < kMaxHeapBlocks; block = rd32(block + kBlockNext)) {
        if (!heap_block(block)) {
            static bool logged = false;
            if (!logged) {
                logged = true;
                log::write("memory", "temporary heap at %08x: free block %u after %08x links to %08x, the rest of the list is skipped", heap, blocks, previous, block);
            }
            break;
        }
        largest = std::max(largest, rd32(block));
        previous = block;
        blocks++;
    }
    return largest;
}

uint32_t block_size(uint32_t size, uint32_t alignment) {
    alignment = std::max<uint32_t>(alignment, 4);
    uint32_t wanted = std::max<uint32_t>(size + 8, std::max<uint32_t>(alignment, 16));
    if (alignment > 4) {
        return (wanted + 2 * (alignment - 1)) & ~(alignment - 1);
    }
    return (wanted + 3) & ~3u;
}

void deferred_free(Cpu& c, HleFunction original) {
    static size_t most = 0;
    uint32_t pool = c.r[3];
    if (rd32(pool + kFreeSlot) != kNoSlot) {
        original(c);
        return;
    }
    g_late_frees.push_back({pool, c.r[4]});
    if (g_late_frees.size() > most) {
        most = g_late_frees.size();
        log::write("memory", "the game's list of frees waiting for the GPU is full, %u kept aside", static_cast<unsigned>(most));
    }
}

void release_deferred_frees(Cpu& c, HleFunction original) {
    uint32_t pool = c.r[3];
    original(c);
    size_t kept = 0;
    for (size_t i = 0; i < g_late_frees.size(); i++) {
        LateFree entry = g_late_frees[i];
        if (entry.pool == pool && rd32(pool + kFreeSlot) != kNoSlot) {
            c.r[3] = pool;
            c.r[4] = entry.pointer;
            call(c, kDeferredFree);
        } else {
            g_late_frees[kept++] = entry;
        }
    }
    g_late_frees.resize(kept);
}

void without_interrupts(Cpu& c, HleFunction original) {
    uint32_t enabled = c.msr & kExternalInterrupts;
    c.msr &= ~kExternalInterrupts;
    original(c);
    c.msr |= enabled;
}

constexpr double kWorldFar = 2000.0;
constexpr double kShadedFar = 500.0;
constexpr double kPictureWidth = 640.0;
constexpr double kPictureHeight = 456.0;
constexpr double kWidestFieldOfView = 180.0;
constexpr double kWidestShadowView = 90.0;
constexpr float kShadowStepBack = 500.0f;
constexpr double kDegreesPerHalfRadian = 360.0 / 3.14159265358979323846;

void culling_frustum(Cpu& c, HleFunction original) {
    gx::render::Canvas canvas = gx::render::shared_canvas();
    float field = static_cast<float>(c.f[1]);
    if ((canvas.margin_x != 0 || canvas.margin_y != 0) && c.f[4] >= kWorldFar && c.f[1] > 0.0 && c.f[1] < kWidestFieldOfView) {
        double wide = (kPictureWidth + 2.0 * canvas.margin_x) / kPictureWidth;
        double tall = (kPictureHeight + 2.0 * canvas.margin_y) / kPictureHeight;
        c.f[1] = std::atan(std::tan(c.f[1] / kDegreesPerHalfRadian) * tall) * kDegreesPerHalfRadian;
        c.f[2] *= wide / tall;
    }
    static const settings::LiveFlag effects("video.effects", "WP_EFFECTS");
    if (!effects() || !gx::render::has_effects() || c.f[4] < kShadedFar || c.f[1] <= 0.0 || c.f[1] >= kWidestShadowView) {
        original(c);
        return;
    }
    // Things beside and behind the camera still throw their shadow into the picture: cull from further back.
    uint32_t matrix = c.r[4];
    gx::push8(0x10);
    gx::push32((gx::render::kViewWords - 1) << 16 | gx::render::kViewRegisters);
    for (uint32_t i = 0; i < 12; i++) {
        gx::push32(rd32(matrix + 4 * i));
    }
    gx::push32(std::bit_cast<uint32_t>(field));
    float kept = rdf32(matrix + 44);
    wrf32(matrix + 44, kept - kShadowStepBack);
    c.f[1] = std::min(c.f[1] * 1.5, kWidestShadowView);
    original(c);
    wrf32(matrix + 44, kept);
}

constexpr uint32_t kWriterState = 0x0C;
constexpr uint32_t kWriting = 1;
constexpr int kPageAtOnce = 4000;
constexpr uint32_t kWriterSound = 0xC4;
constexpr uint32_t kNoWriterSound = 0xFFFFFFFF;

void dialogue_writer_step(Cpu& c, HleFunction original) {
    static const settings::LiveNumber speed("game.text_speed", "WP_TEXT_SPEED");
    uint32_t writer = c.r[3];
    int steps = speed() > 0 ? speed() : kPageAtOnce;
    original(c);
    uint32_t sound = rd32(writer + kWriterSound);
    bool silenced = false;
    while (--steps > 0 && c.r[3] == kWriting && rd32(writer + kWriterState) == kWriting) {
        uint32_t voice = rd32(writer + kWriterSound);
        if (voice != kNoWriterSound || !silenced) {
            sound = silenced ? voice : sound;
            wr32(writer + kWriterSound, kNoWriterSound);
            silenced = true;
        }
        c.r[3] = writer;
        original(c);
    }
    if (silenced) {
        uint32_t voice = rd32(writer + kWriterSound);
        wr32(writer + kWriterSound, voice != kNoWriterSound ? voice : sound);
    }
}

constexpr uint32_t kMovieState = 0x35;
constexpr uint8_t kMoviePlaying = 3;
constexpr uint8_t kMovieEnded = 5;
constexpr uint32_t kMovieSceneStarted = 0x1c;
constexpr uint32_t kSkipButtons = input::kButtonA | input::kButtonPlus;
constexpr int64_t kSkipHoldMs = 800;
constexpr int64_t kSkipSharedMs = 1000;
constexpr float kChargeVeil = 0.35f;
constexpr double kVeilOut = 0.35;
constexpr double kMenuVeilOut = 0.15;
constexpr double kVeilIn = 0.6;
constexpr double kVeilRelease = 0.2;
constexpr int64_t kMovieVeilLongestMs = 4000;

struct MovieSkip {
    uint32_t scene = 0;
    bool armed = false;
    int64_t since = 0;
    bool charging = false;
    bool wanted = false;
};

MovieSkip g_movie_skip;
int64_t g_movie_skipped = 0;
int64_t g_movie_veiled = 0;

void lift_movie_veil(double delay) {
    if (g_movie_veiled != 0) {
        g_movie_veiled = 0;
        gx::set_veil(0.0f, kVeilIn, delay);
    }
}

int64_t steady_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// The player's own name for the button that skips, empty on a touch screen.
std::string skip_button() {
    if (touch::in_use()) {
        return "";
    }
    if (input::gamepad_in_use()) {
        const padmap::Binding binding = padmap::current_mapping()[static_cast<size_t>(keymap::Action::Plus)];
        return binding.empty() ? "" : control_names::pad_binding({binding.front()}, gamepad::shown_family());
    }
    const std::vector<int>& codes = input::bindings().of(keymap::Action::Plus);
    return codes.empty() ? "" : control_names::key(codes.front());
}

bool movie_skip_step(uint32_t owner, bool playing) {
    static const settings::LiveFlag enabled("game.skip_movies", "WP_SKIP_MOVIES");
    MovieSkip& skip = g_movie_skip;
    if (owner != skip.scene) {
        if (skip.charging) {
            gx::set_veil(0.0f, kVeilRelease);
        }
        lift_movie_veil(kVeilOut);
        skip = MovieSkip{};
        skip.scene = owner;
    }
    bool held = (input::held(0) & kSkipButtons) != 0;
    if (!held) {
        skip.armed = true;
        skip.since = 0;
    } else if (skip.armed && skip.since == 0 && !skip.wanted) {
        skip.since = steady_ms();
    }
    int64_t held_for = skip.since != 0 ? steady_ms() - skip.since : 0;
    skip.wanted = playing && (skip.wanted || (enabled() && held_for >= kSkipHoldMs));
    if (coop_skip_ready(skip.wanted, g_movie_skipped != 0 && steady_ms() - g_movie_skipped < kSkipSharedMs)) {
        log::write("game", "movie skipped");
        wr8(kMoviePlayer + kMovieState, kMovieEnded);
        skip.armed = false;
        skip.since = 0;
        skip.charging = false;
        skip.wanted = false;
        gx::set_veil(1.0f, kVeilOut);
        g_movie_veiled = steady_ms();
        g_movie_skipped = g_movie_veiled;
        hint::hide();
        return true;
    }
    if (skip.wanted) {
        skip.armed = false;
        skip.since = 0;
    }
    if (!enabled() || !playing || skip.since == 0) {
        if (skip.charging) {
            skip.charging = false;
            gx::set_veil(0.0f, kVeilRelease);
        }
        hint::hide();
        return false;
    }
    if (!skip.charging) {
        skip.charging = true;
        gx::set_veil(kChargeVeil, (kSkipHoldMs - held_for) / 1000.0);
    }
    hint::hold("hint.skip_movie", skip_button(), kSkipHoldMs / 1000.0, held_for / 1000.0);
    return true;
}

constexpr int64_t kLoneMovieMs = 250;
int64_t g_movie_scene_seen = 0;
bool g_lone_movie = false;

void movie_scene_update(Cpu& c, HleFunction original) {
    uint32_t scene = c.r[3];
    g_movie_scene_seen = steady_ms();
    movie_skip_step(scene, rd8(scene + kMovieSceneStarted) != 0 && rd8(kMoviePlayer + kMovieState) == kMoviePlaying);
    original(c);
    if (c.r[3] != 0) {
        hint::hide();
        lift_movie_veil(kVeilOut);
    }
}

constexpr uint32_t kMessageState = 0x0C;
constexpr uint32_t kMessageWaiting = 3;
constexpr uint32_t kMessageDone = 0;
constexpr uint32_t kMessageFlags = 0x3A;
constexpr uint8_t kMessageConfirmed = 0x04;
constexpr uint64_t kSkipSpeed = 16;
constexpr uint32_t kSkipRetraceSpeed = 4;
constexpr int64_t kSkipLongestMs = 180000;

struct SceneSkip {
    bool armed = false;
    int64_t since = 0;
    bool charging = false;
    bool active = false;
    int64_t started = 0;
    bool hinted = false;
    bool confirming = false;
    bool wanted = false;
    uint64_t normal = 0;
    uint64_t step = 0;
    uint64_t message_waits = 0;
};

SceneSkip g_scene_skip;

void set_input_period(Cpu& c, uint64_t period) {
    write_u64(kInputAlarm + kAlarmPending, period);
    uint32_t saved = c.r[3];
    c.r[3] = kInputAlarm;
    call(c, kApplyAlarmPeriod);
    c.r[3] = saved;
}

void message_update(Cpu& c, HleFunction original) {
    uint32_t message = c.r[3];
    coop_message_window(message);
    uint32_t state = rd32(message + kMessageState);
    if (g_scene_skip.active && state == kMessageWaiting) {
        wr8(message + kMessageFlags, static_cast<uint8_t>(rd8(message + kMessageFlags) | kMessageConfirmed));
    }
    if (state == kMessageWaiting || state == kMessageDone) {
        g_scene_skip.message_waits = g_scene_skip.step;
    }
    original(c);
}

void temp_pool_alloc(Cpu& c, HleFunction original) {
    uint32_t pool = c.r[3];
    uint32_t index = c.r[4];
    uint32_t size = c.r[5];
    uint32_t alignment = c.r[6];
    uint32_t heap = pool + index * kHeapStride;
    uint32_t needed = block_size(size, alignment);
    uint32_t before = largest_free(heap);
    if (before < needed && frees_pending(pool)) {
        auto start = std::chrono::steady_clock::now();
        bool reached = gx::wait_for_token(kTokenWait);
        poll_interrupts(c);
        double waited = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        log::write("memory", "temporary heap %u had %u KB for a %u KB request: waited %.1f ms for the GPU (%s), now %u KB", index, before >> 10, needed >> 10,
                   waited, reached ? "reached" : "not reached", largest_free(heap) >> 10);
        c.r[3] = pool;
        c.r[4] = index;
        c.r[5] = size;
        c.r[6] = alignment;
    }
    without_interrupts(c, original);
}

}

void rush_menus(Cpu& c, bool active) {
    static bool rushing = false;
    static uint64_t normal = 0;
    if (active != rushing) {
        rushing = active;
        gx::set_veil(active ? 1.0f : 0.0f, active ? kMenuVeilOut : kVeilOut);
        set_retrace_speed(active ? kSkipRetraceSpeed : 1);
        audio::set_silenced(active);
        log::write("coop", active ? "menus hidden while they change" : "menus shown again");
    }
    uint64_t period = read_u64(kInputAlarm + kAlarmPeriod);
    if (active && normal == 0) {
        normal = period;
    }
    if (normal != 0 && period != (active ? normal / kSkipSpeed : normal)) {
        set_input_period(c, active ? normal / kSkipSpeed : normal);
    }
    if (!active) {
        normal = 0;
    }
}

bool scene_skipping() {
    return g_scene_skip.active;
}

bool movie_playing() {
    return g_lone_movie || (g_movie_scene_seen != 0 && steady_ms() - g_movie_scene_seen <= kLoneMovieMs);
}

bool skip_scene(Cpu& c, bool scene, bool over, bool title) {
    static const settings::LiveFlag enabled("game.skip_movies", "WP_SKIP_MOVIES");
    SceneSkip& state = g_scene_skip;
    int64_t now = steady_ms();
    if (g_movie_veiled != 0 && now - g_movie_veiled >= kMovieVeilLongestMs) {
        lift_movie_veil(0.0);
    }
    uint8_t movie = rd8(kMoviePlayer + kMovieState);
    if (now - g_movie_scene_seen > kLoneMovieMs) {
        bool playing = movie == kMoviePlaying && !title;
        if (playing || g_lone_movie) {
            if (playing && !g_lone_movie) {
                log::write("game", "movie playing outside a movie scene");
            }
            g_lone_movie = playing;
            movie_skip_step(kMoviePlayer, playing);
            if (playing) {
                return false;
            }
        }
        if (g_movie_veiled != 0 && !playing && movie != kMovieEnded) {
            lift_movie_veil(kVeilOut);
        }
    }
    bool active = state.active;
    if (active && (over || now - state.started >= kSkipLongestMs)) {
        active = false;
    }
    bool usable = !active && scene && enabled() && !g_boot_fast && disc::seconds_since_read("/Movie/") >= 0.5;
    bool held = usable && (input::held(0) & input::kButtonPlus) != 0;
    if (!held) {
        state.armed = usable;
        state.since = 0;
    } else if (state.armed && state.since == 0 && !state.wanted) {
        state.since = now;
    }
    int64_t held_for = state.since != 0 ? now - state.since : 0;
    if (state.since != 0 && held_for >= kSkipHoldMs) {
        state.wanted = true;
        state.since = 0;
        state.armed = false;
    }
    if (!scene || active) {
        state.wanted = false;
    }
    bool movie_shown = movie_playing() || (g_movie_skipped != 0 && now - g_movie_skipped < kSkipSharedMs);
    if (!movie_shown && coop_skip_ready(state.wanted, active)) {
        active = true;
        state.started = now;
        state.wanted = false;
    }
    bool charging = !active && state.since != 0;
    if (charging != state.charging) {
        state.charging = charging;
        if (charging) {
            gx::set_veil(kChargeVeil, (kSkipHoldMs - held_for) / 1000.0);
        } else if (!active) {
            gx::set_veil(0.0f, kVeilRelease);
        }
    }
    if (active != state.active) {
        state.active = active;
        gx::set_veil(active ? 1.0f : 0.0f, active ? kVeilOut : kVeilIn);
        gx::set_screen_hidden(active);
        gx::set_drawing_skipped(active);
        set_retrace_speed(active ? kSkipRetraceSpeed : 1);
        audio::set_silenced(active);
        log::write("game", active ? "cutscene skip" : "cutscene skip ends");
    }
    state.step++;
    bool confirming = active && state.step - state.message_waits <= 2;
    if (confirming != state.confirming) {
        state.confirming = confirming;
        input::set_auto_confirm(confirming, input::kButtonA | input::kButtonTwo);
    }
    uint64_t period = read_u64(kInputAlarm + kAlarmPeriod);
    if (active && state.normal == 0 && period != 0) {
        state.normal = period;
    }
    if (state.normal != 0) {
        uint64_t wanted = active ? state.normal / kSkipSpeed : state.normal;
        if (period != wanted) {
            set_input_period(c, wanted);
        }
        if (!active) {
            state.normal = 0;
        }
    }
    if (active) {
        hint::busy("hint.skipping_scene", skip_button());
        state.hinted = true;
    } else if (state.since != 0) {
        hint::hold("hint.hold_skip_scene", skip_button(), kSkipHoldMs / 1000.0, held_for / 1000.0);
        state.hinted = true;
    } else if (state.hinted) {
        hint::hide();
        state.hinted = false;
    }
    return active;
}

namespace {

void ensure_audio_layout() {
    static const bool configured = [] {
        hle_audio::Layout layout;
        layout.voices = kVoices;
        layout.voice_count = kVoiceCount;
        layout.resume_callback = kResumeCallback;
        layout.aux_return[0] = -0x2a04;
        layout.aux_return[1] = -0x2a06;
        layout.aux_return[2] = -0x2a08;
        hle_audio::configure(layout);
        return true;
    }();
    (void)configured;
}

void audio_hardware_setup(Cpu& c, HleFunction original) {
    ensure_audio_layout();
    if (!hle_audio::active()) {
        original(c);
    }
}

void dsp_mail_taken(Cpu& c, HleFunction original) {
    ensure_audio_layout();
    if (hle_audio::active()) {
        c.r[3] = 0;
        return;
    }
    original(c);
}

template <int Bus, bool Output>
void aux_buffer(Cpu& c, HleFunction original) {
    uint32_t where = c.r[3];
    uint32_t small_data = c.r[13];
    original(c);
    hle_audio::set_aux(Bus, Output, rd32(where), small_data);
}

void ai_register_callback(Cpu& c, HleFunction original) {
    ensure_audio_layout();
    hle_audio::set_dma_callback(c.r[3]);
    original(c);
}

void ai_init_dma(Cpu& c, HleFunction original) {
    ensure_audio_layout();
    hle_audio::set_dma_bytes(c.r[4]);
    original(c);
}

void ai_start_dma(Cpu& c, HleFunction original) {
    original(c);
    hle_audio::start_dma();
}

void ai_stop_dma(Cpu& c, HleFunction original) {
    hle_audio::stop_dma();
    original(c);
}

}

HookFunction hook(const char* name) {
    static const struct {
        const char* name;
        HookFunction function;
    } kHooks[] = {{"FieldCameraUpdate", field_camera}, {"DeferredFree", deferred_free}, {"ReleaseDeferredFrees", release_deferred_frees}, {"TempPoolAlloc", temp_pool_alloc}, {"TempPoolFree", without_interrupts},
                   {"FindResourceByName", find_resource_by_name},
                   {"FindResourceByNameOther", find_resource_by_name},
                   {"FindResourceByNumber", find_resource_by_number},
                   {"EffectPlaced", effect_placed}, {"ShotStart", shot_start}, {"ShotEffectAt", shot_effect_at}, {"AddSceneParameter", add_scene_parameter}, {"FieldDataLoad", field_data_load}, {"EndScene", end_scene}, {"PickScene", pick_scene}, {"SequencerMultiNext", sequencer_multi_next}, {"StoryStage", story_stage}, {"PokemonAppear", pokemon_appear}, {"FileMenuInput", file_menu_input}, {"FileListStep", file_list_step}, {"SceneManagerRunBegin", scene_manager_run_begin}, {"LoopPhaseRun", loop_phase_run},
                   {"DanceFrame", dance_frame}, {"DanceFrameSecondPart", dance_frame_second_part},
                   {"TargetFirst", puppets_skip_in_search}, {"TargetNext", puppets_skip_in_search}, {"TargetNearest", puppets_skip_in_search}, {"TargetAround", puppets_skip_in_search}, {"SlotSearch", puppets_skip_in_search}, {"VisibilityStep", puppets_visibility_step}, {"CharacterStop", puppets_character_stop},
                   {"DanceJudge", dance_judge}, {"BashStep", bash_step}, {"FlightScore", flight_score}, {"CakeScore", cake_score}, {"KPADRead", kpad_read_counted}, {"FrameStep", frame_step}, {"PokemonChoiceInput", pokemon_choice_input}, {"Rand", rand_hook}, {"MessageTextByIndex", message_text_by_index}, {"CullingFrustum", culling_frustum}, {"CameraView", camera_view},
                   {"DialogueWriterStep", dialogue_writer_step}, {"MovieSceneUpdate", movie_scene_update},
                   {"FontResource", font_resource}, {"TextureBind", texture_bind}, {"MessageUpdate", message_update}, {"MessageBubbleStep", message_bubble_step}, {"LayoutDraw", layout_draw}, {"MusicPlay", music_play}, {"PadPressed", pad_pressed},
                   {"KineticEnergyUpdate", kinetic_energy_update}, {"ChaseStep", chase_step}, {"PlayerMove", player_move}, {"MotionStart", motion_start}, {"SoundPlay", sound_play}, {"BeamStart", beam_start}, {"EffectManagerSetUp", puppets_widen_beams}, {"BeamSet", beam_set}, {"BeamMove", beam_move}, {"BeamStop", beam_stop}, {"MinimapUpdate", minimap_update}, {"SoundStop", sound_stop}, {"SoundStopAll", sound_stop_all}, {"EffectAt", effect_at}, {"EffectOn", effect_on}, {"EffectStop0", effect_stop<0xa4>}, {"EffectStop1", effect_stop<0xa8>}, {"EffectStop2", effect_stop<0x98>}, {"EffectStop3", effect_stop<0x9c>}, {"EffectStop4", effect_stop<0xc0>}, {"LifeDamage", life_damage}, {"HitTaken", hit_taken}, {"HitStep", hit_step}, {"StepStart", step_start}, {"ChallengeStatus", challenge_status}, {"BattleStep", battle_step},
                   {"AudioSystemInit", audio_hardware_setup}, {"AudioRateConverterInit", audio_hardware_setup}, {"MixerDspInit", audio_hardware_setup},
                   {"DspCheckMailToDsp", dsp_mail_taken}, {"AuxAInput", aux_buffer<0, false>}, {"AuxAOutput", aux_buffer<0, true>},
                   {"AuxBInput", aux_buffer<1, false>}, {"AuxBOutput", aux_buffer<1, true>}, {"AuxCInput", aux_buffer<2, false>},
                   {"AuxCOutput", aux_buffer<2, true>}, {"AiRegisterDmaCallback", ai_register_callback}, {"AiInitDma", ai_init_dma},
                   {"AiStartDma", ai_start_dma}, {"AiStopDma", ai_stop_dma}};
    for (const auto& entry : kHooks) {
        if (std::strcmp(entry.name, name) == 0) {
            return entry.function;
        }
    }
    return nullptr;
}

}
