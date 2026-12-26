#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

#include "attractions.h"
#include "modifiers.h"
#include "prompts.h"
#include "puppets.h"
#include "wp/audio.h"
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
#ifdef WP_3DS
#include "wp/native_movie.h"
#endif
#include "wp/runtime.h"
#include "wp/settings.h"
#include "wp/touch.h"
#include "wp/video.h"
#include "wp/wiimote.h"
#include "lookup.h"

namespace wp::game {

namespace {

constexpr Description kDescription = {
    "PokePark 2: Wonders Beyond",
    "WondersBeyondRecomp",
    "pokepark2",
    "game/extracted",
    "game/nand",
    "game/settings.ini",
    "game/textures",
    true,
    "1569649565127409705",
    "eliasm4r/WondersBeyondRecomp",
};

// nsNile::nsSequence::SequencerBoot (vtable 0x80453800), state at +4. The game plays Strap (scene 1), which
// also loads the save and the common data, then CheckData (scene 3) when the save is not ready, then
// Hold (scene 2, how to hold the Wii Remote), and returns 2 to go on to the title.
constexpr uint32_t kSaveReady = 0x801313e0;
constexpr uint32_t kStartScene = 0x801313a0;
constexpr uint32_t kSceneFinished = 0x80131290;
constexpr uint32_t kNotStarted = 0xFFFFFFFF;
constexpr uint32_t kSceneStrap = 1;
constexpr uint32_t kSceneHold = 2;
constexpr uint32_t kSceneCheckData = 3;
constexpr uint32_t kStay = 0xFFFFFFFF;
constexpr uint32_t kToTitle = 2;
constexpr uint32_t kParkPrepareState = 0x804bb21c;
constexpr uint32_t kParkPrepared = 2;
constexpr uint32_t kInputAlarm = 0x804BA4D8;
constexpr uint32_t kFrameAlarm = 0x804BA548;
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
void retrace() {
    next_lookup_retrace();
    constexpr uint32_t kPeriod = 0x38;
    constexpr uint32_t kPendingPeriod = 0x40;
    constexpr uint32_t kRunning = 0x6C;
    static const settings::LiveNumber fps("video.fps", "WP_FPS");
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
    pacing::AlarmPeriods wanted = pacing::frame_alarm(read64(kInputAlarm + kPeriod), period, pending, static_cast<int>(fps()), movie);
    if (wanted.period != period) {
        write64(kFrameAlarm + kPeriod, wanted.period);
    }
    if (wanted.pending != pending) {
        write64(kFrameAlarm + kPendingPeriod, wanted.pending);
    }
}

void keep_remote_connected(Cpu& c) {
    log::write("input", "kept Wii Remote %u connected when the game asked to drop it", c.r[3] + 1);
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
constexpr uint32_t kFollowHandle = 0x8001a610;
constexpr uint32_t kFollowMissing = 0x800c6710;
constexpr uint32_t kFollowPosition = 0x800c5d80;
constexpr uint32_t kFollowRelease = 0x800c64c0;
constexpr uint32_t kFollowFrame = 0x40;
constexpr uint32_t kGroundProbe = 0x800277b0;
constexpr uint32_t kFieldCollision = 0x80076e90;
constexpr uint32_t kCollisionSegment = 0x8012dd40;
constexpr uint32_t kCollisionPoint = 0x8012fe60;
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

void camera_view(Cpu& c, HleFunction original) {
    uint32_t camera = c.r[3];
    if (camera == 0 || camera != g_flown_camera || !free_camera::flying()) {
        original(c);
        return;
    }
    uint32_t followed = rd32(camera + kCameraFollowed);
    wr32(camera + kCameraFollowed, kNobodyFollowed);
    original(c);
    wr32(camera + kCameraFollowed, followed);
}

constexpr int kKeyShift = 0x10;
constexpr int kKeyRise = 0x20;
constexpr int kKeySink = 'C';

float fly_key(keymap::Action action) {
    for (int code : input::bindings().of(action)) {
        if (code > 0 && code < 0x100 && video::key_down(code)) {
            return 1.0f;
        }
    }
    return 0.0f;
}

void fly(Cpu& c, uint32_t camera, bool start, float mouse_x, float mouse_y, float seconds, float eye[3], float target[3]) {
    static float yaw = 0.0f;
    static float pitch = 0.0f;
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
    pad_along -= fingers.stick_y;
    pad_side += fingers.stick_x;
    pad_rise += ((fingers.buttons & input::kButtonA) ? 1.0f : 0.0f) - ((fingers.buttons & input::kButtonB) ? 1.0f : 0.0f);
    pad_fast = pad_fast || (fingers.buttons & input::kButtonTwo) != 0;
    float along = std::clamp(fly_key(keymap::Action::Up) - fly_key(keymap::Action::Down) + pad_along, -1.0f, 1.0f);
    float side = std::clamp(fly_key(keymap::Action::Right) - fly_key(keymap::Action::Left) + pad_side, -1.0f, 1.0f);
    float rise = std::clamp((video::key_down(kKeyRise) ? 1.0f : 0.0f) - (video::key_down(kKeySink) ? 1.0f : 0.0f) + pad_rise, -1.0f, 1.0f);
    float step = kFlySpeed * seconds * (video::key_down(kKeyShift) || pad_fast ? kFlyFast : 1.0f);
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

void kpad_read(Cpu& c, HleFunction original) {
    uint32_t channel = c.r[3];
    original(c);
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
    return (block & 3) == 0 && !slow_address(block) && offset(block) + kBlockNext + 4 <= kPhysicalSize;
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
constexpr double kPictureWidth = 640.0;
constexpr double kPictureHeight = 456.0;
constexpr double kWidestFieldOfView = 180.0;
constexpr double kDegreesPerHalfRadian = 360.0 / 3.14159265358979323846;

void culling_frustum(Cpu& c, HleFunction original) {
    gx::render::Canvas canvas = gx::render::shared_canvas();
    if ((canvas.margin_x != 0 || canvas.margin_y != 0) && c.f[4] >= kWorldFar && c.f[1] > 0.0 && c.f[1] < kWidestFieldOfView) {
        double wide = (kPictureWidth + 2.0 * canvas.margin_x) / kPictureWidth;
        double tall = (kPictureHeight + 2.0 * canvas.margin_y) / kPictureHeight;
        c.f[1] = std::atan(std::tan(c.f[1] / kDegreesPerHalfRadian) * tall) * kDegreesPerHalfRadian;
        c.f[2] *= wide / tall;
    }
    original(c);
}

void read_uncomp_lz(Cpu& c, HleFunction original) {
#ifndef WP_3DS
    original(c);
    return;
#endif
    const uint32_t context = c.r[3];
    uint32_t src = c.r[4];
    int32_t len = static_cast<int32_t>(c.r[5]);
    uint32_t dest = rd32(context);
    int32_t count = static_cast<int32_t>(rd32(context + 4));
    const int32_t force = static_cast<int32_t>(rd32(context + 8));
    int32_t length = static_cast<int32_t>(rd32(context + 0xC));
    uint8_t length_flag = rd8(context + 0x10);
    uint8_t flags = rd8(context + 0x11);
    uint8_t flag_index = rd8(context + 0x12);
    uint8_t header = rd8(context + 0x13);
    uint8_t extended = rd8(context + 0x14);
    auto finish = [&](uint32_t result) {
        wr32(context, dest);
        wr32(context + 4, static_cast<uint32_t>(count));
        wr32(context + 0xC, static_cast<uint32_t>(length));
        wr8(context + 0x10, length_flag);
        wr8(context + 0x11, flags);
        wr8(context + 0x12, flag_index);
        wr8(context + 0x13, header);
        wr8(context + 0x14, extended);
        c.r[3] = result;
    };
    if (header != 0) {
        if (header == 8) {
            uint8_t kind = rd8(src);
            if ((kind & 0xF0) != 0x10) {
                return finish(0xFFFFFFFFu);
            }
            extended = kind & 0xF;
            if (extended > 1) {
                return finish(0xFFFFFFFFu);
            }
        }
        int32_t left = len;
        int32_t used = 0;
        while (header != 0) {
            header--;
            if (header <= 3) {
                count = static_cast<int32_t>(static_cast<uint32_t>(count) | (static_cast<uint32_t>(rd8(src)) << ((3 - header) * 8)));
            } else if (header <= 6) {
                count = static_cast<int32_t>(static_cast<uint32_t>(count) | (static_cast<uint32_t>(rd8(src)) << ((6 - header) * 8)));
            }
            src++;
            used++;
            if (header == 4 && count > 0) {
                header = 0;
            }
            if (--left == 0 && header != 0) {
                break;
            }
        }
        if (header == 0 && force > 0 && force < count) {
            count = force;
        }
        len -= used;
        if (len == 0) {
            return finish(header == 0 ? static_cast<uint32_t>(count) : 0xFFFFFFFFu);
        }
    }
    while (count > 0) {
        if (flag_index == 0) {
            if (len == 0) {
                return finish(static_cast<uint32_t>(count));
            }
            flags = rd8(src++);
            len--;
            flag_index = 8;
            continue;
        }
        if (len == 0) {
            return finish(static_cast<uint32_t>(count));
        }
        if ((flags & 0x80) == 0) {
            wr8(dest++, rd8(src++));
            len--;
            count--;
        } else {
            while (length_flag != 0) {
                uint8_t step = static_cast<uint8_t>(length_flag - 1);
                length_flag = step;
                if (extended == 0) {
                    length = rd8(src++) + 0x30;
                    length_flag = 0;
                } else if (step == 2) {
                    uint32_t byte = rd8(src++);
                    length = static_cast<int32_t>(byte);
                    uint32_t top = byte >> 4;
                    if (top == 1) {
                        length = static_cast<int32_t>(((byte << 16) & 0xF0000) + 0x1110);
                    } else if (top == 0) {
                        length = static_cast<int32_t>(((byte << 8) & 0xF00) + 0x110);
                        length_flag = 1;
                    } else {
                        length = static_cast<int32_t>(byte + 0x10);
                        length_flag = 0;
                    }
                } else if (step == 1) {
                    length += static_cast<int32_t>(static_cast<uint32_t>(rd8(src++)) << 8);
                } else if (step == 0) {
                    length += rd8(src++);
                }
                if (--len == 0) {
                    return finish(static_cast<uint32_t>(count));
                }
            }
            uint32_t distance = ((static_cast<uint32_t>(length) << 8) & 0xF00) | rd8(src);
            distance += 1;
            length >>= 4;
            len--;
            src++;
            length_flag = 3;
            if (length > count) {
                if (force == 0) {
                    return finish(0xFFFFFFFCu);
                }
                length = count;
            }
            while (length > 0) {
                wr8(dest, rd8(dest - distance));
                dest++;
                count--;
                length--;
            }
        }
        if (count == 0) {
            break;
        }
        flags = static_cast<uint8_t>(flags << 1);
        flag_index--;
    }
    if (force == 0 && static_cast<uint32_t>(len) > 0x20) {
        return finish(0xFFFFFFFDu);
    }
    finish(0);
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

constexpr uint32_t kMoviePlayer = 0x804cf758;
constexpr uint32_t kMovieState = 0x35;
constexpr uint8_t kMoviePlaying = 3;
constexpr uint8_t kMovieEnded = 5;
constexpr uint32_t kMovieSceneStarted = 0x1c;
constexpr uint32_t kSkipButtons = input::kButtonA | input::kButtonPlus;
constexpr int64_t kSkipHoldMs = 800;
constexpr float kChargeVeil = 0.35f;
constexpr double kVeilOut = 0.35;
constexpr double kVeilIn = 0.6;
constexpr double kVeilRelease = 0.2;
constexpr int64_t kMovieVeilLongestMs = 4000;

struct MovieSkip {
    uint32_t scene = 0;
    bool armed = false;
    int64_t since = 0;
    bool charging = false;
};

MovieSkip g_movie_skip;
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
#ifdef WP_3DS
    if (enabled() && playing) {
        log::write("game", "movie skipped");
        wr8(kMoviePlayer + kMovieState, kMovieEnded);
        return true;
    }
#endif
    bool held = (input::held(0) & kSkipButtons) != 0;
    if (!held) {
        skip.armed = true;
        skip.since = 0;
    } else if (skip.armed && skip.since == 0) {
        skip.since = steady_ms();
    }
    int64_t held_for = skip.since != 0 ? steady_ms() - skip.since : 0;
    if (!enabled() || !playing || skip.since == 0) {
        if (skip.charging) {
            skip.charging = false;
            gx::set_veil(0.0f, kVeilRelease);
        }
        hint::hide();
        return false;
    }
    if (held_for >= kSkipHoldMs) {
        log::write("game", "movie skipped");
        wr8(kMoviePlayer + kMovieState, kMovieEnded);
        skip.armed = false;
        skip.since = 0;
        skip.charging = false;
        gx::set_veil(1.0f, kVeilOut);
        g_movie_veiled = steady_ms();
        hint::hide();
        return true;
    }
    if (!skip.charging) {
        skip.charging = true;
        gx::set_veil(kChargeVeil, (kSkipHoldMs - held_for) / 1000.0);
    }
    hint::hold("hint.skip_movie", kSkipHoldMs / 1000.0, held_for / 1000.0);
    return true;
}

constexpr uint32_t kMoviePicture = 0x28;
constexpr uint32_t kMoviePictures = 0x24;
constexpr uint32_t kMovieWidth = 0x0c;
constexpr uint32_t kMovieHeight = 0x10;
constexpr uint32_t kMovieName = 0x3a;
constexpr uint32_t kMovieFrame = 0x84;
constexpr uint32_t kFramePlanes[3] = {0x14, 0x1c, 0x24};

std::string movie_name(uint32_t player) {
    std::string name;
    for (uint32_t i = 0; i < 64; i++) {
        char letter = static_cast<char>(rd8(player + kMovieName + i));
        if (letter == 0) {
            break;
        }
        name += letter;
    }
    size_t slash = name.find_last_of('/');
    size_t dot = name.find_last_of('.');
    return name.substr(slash == std::string::npos ? 0 : slash + 1, dot == std::string::npos || dot < slash ? std::string::npos : dot - slash - 1);
}

#ifndef WP_3DS
void dump_movie_picture(uint32_t player, const char* directory) {
    static std::FILE* file = nullptr;
    static uint32_t last = 0;
    static std::vector<uint8_t> planes;
    static std::vector<std::string> dumped;
    if (rd8(player + kMovieState) != kMoviePlaying) {
        return;
    }
    uint32_t picture = rd32(player + kMoviePicture);
    if (!file) {
        if (picture > 1) {
            return;
        }
        std::string name = movie_name(player);
        if (std::find(dumped.begin(), dumped.end(), name) != dumped.end()) {
            return;
        }
        dumped.push_back(name);
        file = std::fopen((std::string(directory) + "/" + name + ".yuv").c_str(), "wb");
        if (!file) {
            return;
        }
        last = picture;
        picture++;
        log::write("game", "movie dump %s %ux%u starts at audio frame %u", name.c_str(), rd32(player + kMovieWidth), rd32(player + kMovieHeight), audio::dumped_frames());
    }
    uint32_t total = rd32(player + kMoviePictures);
    if (picture < last || last >= total) {
        log::write("game", "movie dump ends at audio frame %u after %u pictures", audio::dumped_frames(), last);
        std::fclose(file);
        file = nullptr;
        return;
    }
    if (picture == last) {
        return;
    }
    uint32_t width = rd32(player + kMovieWidth);
    uint32_t height = rd32(player + kMovieHeight);
    uint32_t frame = rd32(player + kMovieFrame);
    planes.assign(width * height * 3 / 2, 0);
    uint8_t* out = planes.data();
    for (int p = 0; p < 3; p++) {
        uint32_t w = p ? width / 2 : width;
        uint32_t h = p ? height / 2 : height;
        uint32_t source = rd32(frame + kFramePlanes[p]);
        for (uint32_t y = 0; y < h; y++) {
            for (uint32_t x = 0; x < w; x++) {
                *out++ = rd8(source + ((y / 4) * (w / 8) + x / 8) * 32 + (y % 4) * 8 + x % 8);
            }
        }
    }
    for (; last < picture; last++) {
        std::fwrite(planes.data(), 1, planes.size(), file);
    }
}
#endif

#ifdef WP_3DS
constexpr uint32_t kObjectUpdate = 0x800c40b0;
constexpr uint32_t kObjectMove = 0x800c3ca0;
constexpr uint32_t kPokemonUpdate = 0x800fd370;
constexpr uint32_t kPokemonMove = 0x800fd2e0;
constexpr uint32_t kObjectState = 0x18;
constexpr uint32_t kObjectAccessor = 0xc;
constexpr uint32_t kPostureSlot = 0x40;
constexpr uint32_t kPositionSlot = 0x54;
constexpr uint32_t kHeroTable = 0x8044bb9c;
constexpr float kFarObject = 100.0f;
constexpr uint32_t kFarStride = 8;
constexpr uint32_t kRecheckSteps = 64;

struct TrackedObject {
    uint32_t table = 0;
    uint32_t position = 0;
    uint32_t checked = 0;
};

std::unordered_map<uint32_t, TrackedObject> g_tracked;
uint32_t g_object_step = 0;
float g_hero[3] = {};
uint32_t g_far_skipped = 0;

uint32_t object_position(Cpu& c, uint32_t object) {
    TrackedObject& tracked = g_tracked[object];
    if (tracked.table == rd32(object) && g_object_step - tracked.checked < kRecheckSteps) {
        return tracked.position;
    }
    uint32_t saved[2] = {c.r[3], c.r[4]};
    uint32_t link = c.lr;
    auto method = [&](uint32_t self, uint32_t slot) {
        c.r[3] = self;
        call(c, rd32(rd32(self) + slot));
        return c.r[3];
    };
    uint32_t accessor = rd32(object + kObjectAccessor);
    uint32_t posture = method(accessor, kPostureSlot);
    uint32_t position = posture ? method(posture, kPositionSlot) : 0;
    c.r[3] = saved[0];
    c.r[4] = saved[1];
    c.lr = link;
    if (position && rdf32(position) == 0.0f && rdf32(position + 4) == 0.0f && rdf32(position + 8) == 0.0f) {
        position = 0;
    }
    tracked = {rd32(object), position, g_object_step};
    return position;
}
#endif

void task_execute(Cpu& c, HleFunction original) {
#ifdef WP_3DS
    if (!park_scene()) {
        g_tracked.clear();
        original(c);
        return;
    }
    uint32_t task = c.r[3];
    uint32_t object = rd32(task + 0xc) + rd32(task + 0x10);
    int32_t index = static_cast<int32_t>(rd32(task + 0x14));
    uint32_t function = rd32(task + 0x18);
    if (index >= 0) {
        function = rd32(rd32(object + function) + static_cast<uint32_t>(index));
    }
    if (!(function == kObjectUpdate || function == kObjectMove || function == kPokemonUpdate || function == kPokemonMove) || rd8(object + kObjectState) == 0) {
        original(c);
        return;
    }
    uint32_t position = object_position(c, object);
    if (position && rd32(object) == kHeroTable) {
        if (function == kObjectUpdate && ++g_object_step % 600 == 0) {
            log::write("objects", "%u far object updates skipped in the last 600 steps, %u objects known", g_far_skipped, static_cast<unsigned>(g_tracked.size()));
            g_far_skipped = 0;
        }
        for (uint32_t i = 0; i < 3; i++) {
            g_hero[i] = rdf32(position + 4 * i);
        }
    } else if (position) {
        float dx = rdf32(position) - g_hero[0];
        float dz = rdf32(position + 8) - g_hero[2];
        if (dx * dx + dz * dz > kFarObject * kFarObject && (g_object_step + (object >> 5)) % kFarStride != 0) {
            g_far_skipped++;
            return;
        }
    }
#endif
    original(c);
}

void movie_player_update(Cpu& c, HleFunction original) {
#ifdef WP_3DS
    if (rd8(c.r[3] + kMovieState) == kMoviePlaying && native_movie::step(movie_name(c.r[3]))) {
        return;
    }
    static const settings::LiveNumber freeze_at("game.movie_freeze", "WP_MOVIE_FREEZE");
    static bool frozen = false;
    static int64_t last_call = 0;
    int64_t now = steady_ms();
    if (now - last_call > 1000) {
        frozen = false;
    }
    last_call = now;
    if (frozen) {
        return;
    }
    uint32_t player = c.r[3];
    original(c);
    frozen = rd32(player + kMoviePicture) >= static_cast<uint32_t>(freeze_at() > 0 ? freeze_at() : 150);
#else
    static const char* dump_directory = std::getenv("WP_DUMP_MOVIE");
    uint32_t player = c.r[3];
    original(c);
    if (dump_directory) {
        dump_movie_picture(player, dump_directory);
    }
#endif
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
constexpr uint64_t kLoadingSpeed = 4;
[[maybe_unused]] constexpr uint64_t kLoadingFrames = 2;
constexpr uint32_t kSkipRetraceSpeed = 4;
constexpr int64_t kSkipLongestMs = 180000;

struct SceneSkip {
    bool armed = false;
    bool fast = false;
    int64_t since = 0;
    bool charging = false;
    bool active = false;
    int64_t started = 0;
    bool hinted = false;
    bool confirming = false;
    uint64_t normal = 0;
    uint64_t speed = 1;
    uint64_t step = 0;
    uint64_t message_waits = 0;
};

SceneSkip g_scene_skip;

void set_alarm_period(Cpu& c, uint32_t alarm, uint64_t period) {
    write_u64(alarm + kAlarmPending, period);
    uint32_t saved = c.r[3];
    c.r[3] = alarm;
    call(c, kApplyAlarmPeriod);
    c.r[3] = saved;
}

void pace_scene(Cpu& c, uint64_t speed) {
    SceneSkip& state = g_scene_skip;
    const bool fast = speed > 1;
    state.speed = speed;
    if (fast != state.fast) {
        state.fast = fast;
        set_retrace_speed(fast ? kSkipRetraceSpeed : 1);
    }
    const uint64_t period = read_u64(kInputAlarm + kAlarmPeriod);
    if (fast && state.normal == 0) {
        state.normal = period;
    }
    if (state.normal == 0) {
        return;
    }
    const uint64_t wanted = state.normal / speed;
    if (period != wanted) {
        set_alarm_period(c, kInputAlarm, wanted);
    }
#ifdef WP_3DS
    const uint64_t frame = state.normal * 2 / std::min(speed, kLoadingFrames);
    if (read_u64(kFrameAlarm + kAlarmPeriod) != frame) {
        set_alarm_period(c, kFrameAlarm, frame);
    }
#endif
    if (!fast) {
        state.normal = 0;
    }
}

void loading_pokemon_update(Cpu& c, HleFunction original) {
    constexpr uint32_t kSetAnimationRate = 0x801629D0;
    constexpr uint32_t kEveryAnimation = 0x3F;
    constexpr uint32_t kLoadingModels = 0x04;
    constexpr uint32_t kLoadingModelCount = 5;
    static uint64_t applied = 1;
    const uint32_t menu = c.r[3];
    original(c);
    const uint64_t speed = g_scene_skip.speed;
    if (speed == 1 && applied == 1) {
        return;
    }
    applied = speed;
    for (uint32_t i = 0; i < kLoadingModelCount; i++) {
        const uint32_t model = rd32(menu + kLoadingModels + 4 * i);
        if (model != 0) {
            c.r[3] = model;
            c.r[4] = kEveryAnimation;
            c.f[1] = 1.0 / static_cast<double>(speed);
            call(c, kSetAnimationRate);
        }
    }
}

void message_update(Cpu& c, HleFunction original) {
    uint32_t message = c.r[3];
    uint32_t state = rd32(message + kMessageState);
    if (g_scene_skip.active && state == kMessageWaiting) {
        wr8(message + kMessageFlags, static_cast<uint8_t>(rd8(message + kMessageFlags) | kMessageConfirmed));
    }
    if (state == kMessageWaiting || state == kMessageDone) {
        g_scene_skip.message_waits = g_scene_skip.step;
    }
    original(c);
#ifdef __3DS__
    message_typed(message);
#endif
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

bool skip_scene(Cpu& c, bool scene, bool over, bool title, bool loading) {
    static const settings::LiveFlag enabled("game.skip_movies", "WP_SKIP_MOVIES");
    SceneSkip& state = g_scene_skip;
    int64_t now = steady_ms();
    if (g_movie_veiled != 0 && now - g_movie_veiled >= kMovieVeilLongestMs) {
        lift_movie_veil(0.0);
    }
    uint8_t movie = rd8(kMoviePlayer + kMovieState);
#ifdef WP_3DS
    if (movie == kMoviePlaying && enabled() && !title) {
        log::write("game", "movie skipped");
        wr8(kMoviePlayer + kMovieState, kMovieEnded);
        movie = kMovieEnded;
    }
#endif
    if (now - g_movie_scene_seen > kLoneMovieMs) {
        bool playing = movie == kMoviePlaying && !title;
        if (playing || g_lone_movie) {
            if (playing && !g_lone_movie) {
                log::write("game", "movie playing outside a movie scene");
            }
            g_lone_movie = playing;
            movie_skip_step(kMoviePlayer, playing);
            if (playing) {
                if (!state.active) {
                    pace_scene(c, 1);
                }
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
#ifdef WP_3DS
    constexpr uint32_t kSkipButtons = input::kButtonPlus | input::kButtonTwo;
#else
    constexpr uint32_t kSkipButtons = input::kButtonPlus;
#endif
    bool held = usable && (input::held(0) & kSkipButtons) != 0;
    if (!held) {
        state.armed = usable;
        state.since = 0;
    } else if (state.armed && state.since == 0) {
        state.since = now;
    }
    int64_t held_for = state.since != 0 ? now - state.since : 0;
    if (state.since != 0 && held_for >= kSkipHoldMs) {
        active = true;
        state.started = now;
        state.since = 0;
        state.armed = false;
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
        audio::set_silenced(active);
        log::write("game", active ? "cutscene skip" : "cutscene skip ends");
    }
    state.step++;
    bool confirming = active && state.step - state.message_waits <= 2;
    if (confirming != state.confirming) {
        state.confirming = confirming;
        input::set_auto_confirm(confirming, input::kButtonA | input::kButtonTwo);
    }
    pace_scene(c, active ? kSkipSpeed : loading && movie != kMoviePlaying && !g_boot_fast ? kLoadingSpeed : 1);
    if (active) {
        hint::busy("hint.skipping_scene");
        state.hinted = true;
    } else if (state.since != 0) {
        hint::hold("hint.hold_skip_scene", kSkipHoldMs / 1000.0, held_for / 1000.0);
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
        layout.voices = 0x804b1b10;
        layout.voice_count = 0x804b1b1c;
        layout.resume_callback = 0x802b7060;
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

void checksum(Cpu& c, HleFunction) {
    constexpr uint32_t kNibbleTable = 0x8041b9d0;
    static uint32_t table[256];
    static bool ready = false;
    if (!ready) {
        uint32_t nibbles[16];
        for (int i = 0; i < 16; i++) {
            nibbles[i] = rd32(kNibbleTable + i * 4);
        }
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t crc = i;
            crc = (crc >> 4) ^ nibbles[crc & 0xF];
            crc = (crc >> 4) ^ nibbles[crc & 0xF];
            table[i] = crc;
        }
        ready = true;
    }
    uint32_t address = c.r[3];
    uint32_t length = c.r[4];
    uint32_t crc = 0xFFFFFFFFu;
    while (length) {
        uint32_t run = std::min<uint32_t>(length, 0x10000 - (address & 0xFFFF));
        const uint8_t* bytes = host(address);
        for (uint32_t i = 0; i < run; i++) {
            crc = (crc >> 8) ^ table[(crc ^ bytes[i]) & 0xFF];
        }
        address += run;
        length -= run;
    }
    c.r[3] = ~crc;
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

#ifdef WP_3DS
constexpr uint32_t kGraphicsState = 0x5388;
constexpr uint32_t kProjectionType = 0x528;
constexpr uint32_t kProjection = 0x52C;
constexpr uint32_t kViewMatrices = 0x804DFBB0;
constexpr uint32_t kShapeMatrix = 0x8;
constexpr uint32_t kShapeListOffset = 0x2C;
constexpr uint32_t kSameMaterial = 0x10;
constexpr uint32_t kSameShape = 0x2;

bool shape_hidden(uint32_t shape, uint32_t matrix, uint32_t small_data) {
    const int32_t slot = static_cast<int32_t>(rd32(shape + kShapeMatrix));
    const uint32_t offset = rd32(shape + kShapeListOffset);
    float low[3];
    float high[3];
    if (slot < 0 || offset == 0 || !gx::shape_box(shape + 0x24 + offset, low, high)) {
        return false;
    }
    if (matrix == 0) {
        const uint32_t matrices = rd32(kViewMatrices);
        if (matrices == 0) {
            return false;
        }
        matrix = matrices + static_cast<uint32_t>(slot & 0xFFFF) * 0x30;
    }
    const uint32_t state = rd32(small_data - kGraphicsState);
    if (rd32(state + kProjectionType) != 0) {
        return false;
    }
    float eye[3][4];
    for (uint32_t row = 0; row < 3; row++) {
        for (uint32_t k = 0; k < 4; k++) {
            eye[row][k] = static_cast<float>(rdf32(matrix + 16 * row + 4 * k));
        }
    }
    const float a = static_cast<float>(rdf32(state + kProjection));
    const float b = static_cast<float>(rdf32(state + kProjection + 4));
    const float d = static_cast<float>(rdf32(state + kProjection + 8));
    const float e = static_cast<float>(rdf32(state + kProjection + 12));
    const float planes[5][2] = {{a, b - 1.0f}, {-a, -b - 1.0f}, {d, e - 1.0f}, {-d, -e - 1.0f}, {0.0f, -1.0f}};
    for (uint32_t p = 0; p < 5; p++) {
        const float* side = eye[p < 2 ? 0 : 1];
        float reach = planes[p][0] * side[3] + planes[p][1] * eye[2][3];
        for (uint32_t k = 0; k < 3; k++) {
            const float n = planes[p][0] * side[k] + planes[p][1] * eye[2][k];
            reach += n * (n > 0.0f ? high[k] : low[k]);
        }
        if (reach < 0.0f) {
            return true;
        }
    }
    return false;
}
#endif

void draw_model_shape(Cpu& c, HleFunction original) {
#ifdef WP_3DS
    static uint32_t material = 0;
    static uint32_t skipped = 0;
    const uint32_t shape = rd32(c.r[4]);
    const uint32_t current = rd32(c.r[3]);
    if (!(c.r[7] & kSameMaterial) || current != material) {
        skipped = 0;
    }
    material = current;
    if (shape != 0 && shape_hidden(shape, c.r[5], c.r[2])) {
        skipped |= ~c.r[7] & (kSameMaterial | kSameShape);
        return;
    }
    c.r[7] &= ~skipped;
    skipped = 0;
#endif
    original(c);
}

void glow_draw([[maybe_unused]] Cpu& c, [[maybe_unused]] HleFunction original) {
#ifndef WP_3DS
    original(c);
#endif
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
                   {"LinkScripts", link_scripts},
                   {"EffectPlaced", effect_placed}, {"ShotStart", shot_start}, {"ShotEffectAt", shot_effect_at}, {"AddSceneParameter", add_scene_parameter}, {"PickScene", pick_scene}, {"SceneManagerRunBegin", scene_manager_run_begin},
                   {"DanceFrame", dance_frame}, {"DanceFrameSecondPart", dance_frame_second_part},
                   {"TargetFirst", puppets_skip_in_search}, {"TargetNext", puppets_skip_in_search}, {"TargetNearest", puppets_skip_in_search}, {"TargetAround", puppets_skip_in_search}, {"SlotSearch", puppets_skip_in_search}, {"VisibilityStep", puppets_visibility_step},
                   {"DanceJudge", dance_judge}, {"KPADRead", kpad_read}, {"CullingFrustum", culling_frustum}, {"ReadUncompLZ", read_uncomp_lz}, {"MoviePlayerUpdate", movie_player_update}, {"TaskExecute", task_execute}, {"CameraView", camera_view},
                   {"DialogueWriterStep", dialogue_writer_step}, {"MovieSceneUpdate", movie_scene_update},
                   {"FontResource", font_resource}, {"TextureBind", texture_bind}, {"MessageFileInit", message_file_init}, {"MessageUpdate", message_update}, {"LoadingPokemonUpdate", loading_pokemon_update}, {"LayoutDraw", layout_draw},
                   {"KineticEnergyUpdate", kinetic_energy_update}, {"ChaseStep", chase_step}, {"PlayerMove", player_move}, {"MotionStart", motion_start}, {"SoundPlay", sound_play}, {"BeamStart", beam_start}, {"EffectManagerSetUp", puppets_widen_beams}, {"BeamSet", beam_set}, {"BeamMove", beam_move}, {"BeamStop", beam_stop}, {"MinimapUpdate", minimap_update}, {"SoundStop", sound_stop}, {"SoundStopAll", sound_stop_all}, {"EffectAt", effect_at}, {"EffectOn", effect_on}, {"EffectStop0", effect_stop<0xa4>}, {"EffectStop1", effect_stop<0xa8>}, {"EffectStop2", effect_stop<0x98>}, {"EffectStop3", effect_stop<0x9c>}, {"EffectStop4", effect_stop<0xc0>}, {"LifeDamage", life_damage},
                   {"AudioSystemInit", audio_hardware_setup}, {"AudioRateConverterInit", audio_hardware_setup}, {"MixerDspInit", audio_hardware_setup},
                   {"DspCheckMailToDsp", dsp_mail_taken}, {"Checksum", checksum}, {"AuxAInput", aux_buffer<0, false>}, {"AuxAOutput", aux_buffer<0, true>},
                   {"AuxBInput", aux_buffer<1, false>}, {"AuxBOutput", aux_buffer<1, true>}, {"AuxCInput", aux_buffer<2, false>},
                   {"AuxCOutput", aux_buffer<2, true>}, {"AiRegisterDmaCallback", ai_register_callback}, {"AiInitDma", ai_init_dma},
                   {"AiStartDma", ai_start_dma}, {"AiStopDma", ai_stop_dma}, {"GlowDraw", glow_draw}, {"DrawModelShape", draw_model_shape}};
    for (const auto& entry : kHooks) {
        if (std::strcmp(entry.name, name) == 0) {
            return entry.function;
        }
    }
    return nullptr;
}

}
