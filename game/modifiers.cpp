#include "modifiers.h"
#include "coop_menu.h"

#include "attractions.h"
#include "puppets.h"
#include "coop.h"
#include "coop_rules.h"
#include "swim_animations.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "wp/cpu.h"
#include "wp/disc.h"
#include "wp/ghosts.h"
#include "wp/input.h"
#include "wp/log.h"
#include "wp/memory.h"
#include "wp/online.h"
#include "wp/settings.h"
#include "wp/ui_text.h"

namespace wp::game {

namespace {

constexpr uint32_t kGlobalManagerGet = 0x80074c10;
constexpr uint32_t kSaveData = 0x48;
constexpr uint32_t kSaveBerries = 0x1474;
constexpr uint32_t kSaveHero = 0x14a9;
constexpr uint32_t kSaveHeroes = 0x14a8;
constexpr int kSwitchMenuFrames = 30;
constexpr uint32_t kPlayMode = 0x804bb280;
constexpr uint32_t kPlayModeFree = 1;
constexpr uint32_t kSaveChapter = 0;
constexpr uint16_t kFirstChapter = 90;
constexpr uint16_t kNewGameChapter = 90;
constexpr const char* kHeroNames[] = {"pikachu", "oshawott", "snivy", "tepig"};
constexpr int32_t kMaxBerries = 99999;
constexpr uint32_t kTopSpeed = 0x30;
constexpr std::array<uint32_t, 5> kSpeedFields = {0x28, 0x2c, 0x30, 0x38, 0x3c};
constexpr int kChasedFrames = 4;
constexpr uint32_t kPlayerTable = 0x8044bb9c;
constexpr uint32_t kPlayerBody = 0x9c;
constexpr uint32_t kBodyPosition = 0x8;
constexpr uint32_t kPlayerAccessor = 0xc;
constexpr uint32_t kAccessorLife = 0x60;
constexpr uint32_t kOtherLife = 0x64;
constexpr float kHardSpeed = 1.25f;
constexpr float kHardDamage = 1.5f;
constexpr float kHardLife = 1.5f;
constexpr float kChasePerPlayer = 0.1f;
constexpr int kFighterFrames = 1800;
constexpr uint32_t kPastPointers = 0x81800000;
constexpr uint32_t kMoveFrame = 0x20;
constexpr float kLongestStep = 3.0f;
constexpr uint32_t kCameraShownEye = 0x18;
constexpr uint32_t kCameraTarget = 0x28;
constexpr uint32_t kCameraView = 0x48;
constexpr float kMarkerHeight = 5.0f;

uint32_t g_player = 0;
uint32_t g_field_camera = 0;
uint32_t g_render_camera = 0;
constexpr uint32_t kCameraManager = 0x80074cf0;
constexpr uint32_t kCameraList = 0x1c;
constexpr uint32_t kCameraListRoom = 0x20;
constexpr uint32_t kCameraListFirst = 0x24;
constexpr uint32_t kCameraListCount = 0x28;
constexpr uint32_t kScreenCameraId = 0x58;
constexpr uint32_t kFirstPointer = 0x80000000;
int g_frames_since_move = 1000;
constexpr int kPlayerActiveFrames = 4;
constexpr uint32_t kPlacedFlag = 0xb;
constexpr uint32_t kPlacedExtra = 0xc;
constexpr uint32_t kPlacedFlagShift = 16;
constexpr uint32_t kBodyRotation = 0x14;
constexpr uint32_t kPlayerCharacter = 0xa;
constexpr uint32_t kCameraFollowed = 0xb8;
constexpr uint32_t kObjectHandle = 0x4;
uint32_t g_controlled_accessor = 0;
constexpr uint32_t kWholeBody = 0xffffffff;
constexpr uint32_t kOshawott = 1;
constexpr uint32_t kFieldCollisionModule = 0x2c;
constexpr uint32_t kSwimFrame = 0x200;
constexpr uint32_t kSwimVectors = 0x100;
constexpr uint32_t kModelSlot = 0x2c;
constexpr uint32_t kPlaySoundSlot = 0x60;
constexpr uint32_t kEffectStopSlot = 0xa4;
constexpr uint32_t kEffectPlaced = 0x800a10a0;
constexpr uint32_t kWaterEffectFlags = 0x1f;
constexpr uint32_t kIdleRipple = 0x6001002b;
constexpr uint32_t kSwimWake = 0x6001002c;
constexpr uint32_t kSplash = 0x6001002d;
constexpr uint32_t kSplashRing = 0x6001002e;
constexpr uint32_t kSplashSound = 0x407;
constexpr uint32_t kJumpSound = 0x408;
constexpr uint32_t kStrokeSound = 0x409;
constexpr float kJumpSplashScale = 0.9f;
constexpr uint32_t kFloorPolygon = 0x60;
constexpr uint32_t kPolygonGroups = 0x32;
constexpr uint32_t kWaterWallReturn = 0x800dfe30;
constexpr uint32_t kMotionStart = 0x800912a0;
constexpr uint32_t kNoEffect = 0xffffffff;
constexpr uint32_t kFireEffects = 0x20020000;
constexpr uint32_t kFireCharge = 0x2002001d;
constexpr uint32_t kSwimmerCollision = 0x40;
constexpr uint32_t kWaterCollision = 0x80;
constexpr uint32_t kJumpCollision = 0x1e;
constexpr uint32_t kStatusModule = 0x18;
constexpr uint32_t kStatusNow = 0x8;
constexpr uint32_t kStatusJump = 13;
constexpr uint32_t kLongestMotion = 16;
std::string g_motion;
uint32_t g_motion_flags = 0;
uint32_t g_motion_serial = 0;
constexpr uint32_t kSoundSlot = 0x38;
constexpr uint32_t kEffectSlot = 0x3c;
constexpr uint32_t kShotSlot = 0xa0;
constexpr uint32_t kShotAge = 0x20;
constexpr uint32_t kShotEffectAge = 4;
constexpr uint32_t kSoundOwner = 0x8;
constexpr int kEventFrames = 20;
uint32_t g_sound_module = 0;
uint32_t g_effect_module = 0;
std::array<float, 3> g_controlled_position{};
constexpr uint32_t kDrawnPosition = 0x48;
constexpr uint32_t kDrawnRow = 4;
constexpr float kDrawnReach = 40.0f;
std::array<float, 3> g_drawn{};
bool g_drawn_valid = false;
float g_drawn_lift = 0.0f;
constexpr float kLiftReach = 1.0f;
uint32_t g_event_serial = 0;
int g_event_frame = 0;

struct RecentEvent {
    int frame = 0;
    presence::Event event;
};

std::vector<RecentEvent> g_recent;
std::vector<uint32_t> g_playing;
uint32_t g_own_beam = 0xffffffffu;
constexpr uint32_t kSoundIsPlaying = 0x800be650;
constexpr uint32_t kSoundFade = 10;
constexpr size_t kMostPlaying = 24;

uint32_t module_at(uint32_t accessor, uint32_t slot) {
    return rd32(accessor + (rd32(rd32(rd32(accessor) + slot)) & 0xffff));
}

std::array<float, 3> vector_at(uint32_t address) {
    return {rdf32(address), rdf32(address + 4), rdf32(address + 8)};
}

void record(presence::Event event) {
    event.serial = ++g_event_serial;
    g_recent.push_back({g_event_frame, event});
}

std::array<float, 3> from_player(const std::array<float, 3>& point) {
    return {point[0] - g_controlled_position[0], point[1] - g_controlled_position[1], point[2] - g_controlled_position[2]};
}

struct ShownPlayer {
    bool valid = false;
    float distance = 0.0f;
    std::array<float, 3> position{};
    std::array<float, 3> rotation{};
    uint32_t character = 0;
};

ShownPlayer g_shown;

bool g_in_park = false;
int g_park_frame = 0;

bool hard_mode() {
    static const settings::LiveFlag hard("game.hard_mode", "WP_HARD_MODE");
    return hard();
}

int cheat(const settings::LiveNumber& value) {
    return hard_mode() ? 100 : value();
}

struct Fighter {
    uint32_t life = 0;
    int frame = 0;
};

std::array<Fighter, 8> g_fighters;

void note_fighter(uint32_t life) {
    Fighter* slot = &g_fighters[0];
    for (Fighter& entry : g_fighters) {
        if (entry.life == life) {
            slot = &entry;
            break;
        }
        if (entry.frame < slot->frame) {
            slot = &entry;
        }
    }
    if (slot->life != life) {
        log::write("cheats", "hard mode: life %08x is fighting", life);
    }
    slot->life = life;
    slot->frame = g_park_frame;
}

bool fighting(uint32_t accessor) {
    if (accessor < kFirstPointer || accessor >= kPastPointers) {
        return false;
    }
    uint32_t life = rd32(accessor + kOtherLife);
    for (const Fighter& entry : g_fighters) {
        if (entry.life != 0 && entry.life == life && g_park_frame - entry.frame < kFighterFrames) {
            return true;
        }
    }
    return false;
}

struct Chased {
    uint32_t accessor = 0;
    int age = 0;
};

std::array<Chased, 4> g_chased;

bool chased(uint32_t accessor) {
    for (Chased& entry : g_chased) {
        if (entry.accessor != accessor) {
            continue;
        }
        if (++entry.age > kChasedFrames) {
            entry.accessor = 0;
            return false;
        }
        return true;
    }
    return false;
}

}

std::array<float, 3> keep_publishing() {
    g_shown.valid = g_shown.character != 0 || g_shown.position != std::array<float, 3>{};
    return g_shown.position;
}

std::array<float, 3> hero_position() {
    return g_shown.position;
}

std::vector<presence::Event> fresh_events() {
    g_event_frame++;
    g_recent.erase(std::remove_if(g_recent.begin(), g_recent.end(), [](const RecentEvent& recent) { return g_event_frame - recent.frame > kEventFrames; }), g_recent.end());
    std::vector<presence::Event> events;
    for (const RecentEvent& recent : g_recent) {
        events.push_back(recent.event);
    }
    while (events.size() > presence::kMostEvents) {
        auto dropped = static_cast<std::ptrdiff_t>(event_to_drop(events));
        events.erase(events.begin() + dropped);
        g_recent.erase(g_recent.begin() + dropped);
    }
    return events;
}

void publish_player() {
    if (!g_shown.valid || !online::running()) {
        g_shown.valid = false;
        return;
    }
    uint32_t zone = disc::current_field();
    online::update(g_shown.position, zone, {g_shown.rotation, g_shown.character, g_motion, g_motion_flags, g_motion_serial, 0, fresh_events()});
    g_shown.valid = false;
    uint32_t camera = g_render_camera ? g_render_camera : g_field_camera;
    if (!camera) {
        return;
    }
    static const settings::LiveFlag names("online.names", "WP_ONLINE_NAMES");
    std::vector<ghosts::Marker> markers;
    for (const presence::Peer& peer : online::peers()) {
        if (names() && peer.zone != 0 && peer.zone == zone) {
            std::array<float, 3> at = peer.position;
            if (!puppets_position(peer.id, at) && at == std::array<float, 3>{}) {
                continue;
            }
            static const char* const kWaitingTags[] = {nullptr, "online.tag.exit", "online.tag.scene", "online.tag.attraction", "online.tag.challenge"};
            std::string label = peer.name;
            if (peer.pose.waiting < std::size(kWaitingTags) && kWaitingTags[peer.pose.waiting]) {
                label += std::string(" (") + ui::label(kWaitingTags[peer.pose.waiting]) + ")";
            }
            markers.push_back({{at[0], at[1] + kMarkerHeight, at[2]}, label, online::player_color(peer.id)});
        }
    }
    ghosts::View view;
    for (uint32_t i = 0; i < view.size(); i++) {
        view[i] = rdf32(camera + kCameraView + 4 * i);
    }
    ghosts::set_view(view, std::move(markers));
}

void report_ended_sounds(Cpu& c) {
    if (g_playing.empty() || !g_sound_module || !online::running()) {
        g_playing.clear();
        return;
    }
    Cpu saved = c;
    uint32_t stack = c.r[1];
    c.r[1] = stack - kMoveFrame;
    wr32(c.r[1], stack);
    for (auto id = g_playing.begin(); id != g_playing.end();) {
        c.r[3] = g_sound_module;
        c.r[4] = *id;
        call(c, kSoundIsPlaying);
        if (c.r[3] != 0) {
            ++id;
            continue;
        }
        presence::Event event;
        event.kind = 4;
        event.id = *id;
        event.b = kSoundFade;
        record(event);
        id = g_playing.erase(id);
    }
    std::memcpy(c.r, saved.r, sizeof c.r);
    std::memcpy(c.f, saved.f, sizeof c.f);
    std::memcpy(c.ps1, saved.ps1, sizeof c.ps1);
    std::memcpy(c.cr, saved.cr, sizeof c.cr);
    c.lr = saved.lr;
    c.ctr = saved.ctr;
}

uint32_t find_screen_camera(Cpu& c) {
    Cpu saved = c;
    uint32_t stack = c.r[1];
    c.r[1] = stack - kMoveFrame;
    wr32(c.r[1], stack);
    call(c, kCameraManager);
    uint32_t manager = c.r[3];
    std::memcpy(c.r, saved.r, sizeof c.r);
    std::memcpy(c.f, saved.f, sizeof c.f);
    std::memcpy(c.ps1, saved.ps1, sizeof c.ps1);
    std::memcpy(c.cr, saved.cr, sizeof c.cr);
    c.lr = saved.lr;
    c.ctr = saved.ctr;
    if (manager < kFirstPointer) {
        return 0;
    }
    uint32_t cameras = rd32(manager + kCameraList);
    uint32_t room = rd32(manager + kCameraListRoom);
    uint32_t first = rd32(manager + kCameraListFirst);
    uint32_t count = rd32(manager + kCameraListCount);
    uint32_t wanted = rd32(manager + kScreenCameraId);
    if (cameras < kFirstPointer || room == 0 || count > room) {
        return 0;
    }
    for (uint32_t i = 0; i < count; i++) {
        uint32_t camera = rd32(cameras + (first + i) % room * 4);
        if (camera >= kFirstPointer && rd32(camera + kObjectHandle) == wanted) {
            return camera;
        }
    }
    return 0;
}

uint32_t screen_camera(Cpu& c) {
    return online::running() ? find_screen_camera(c) : 0;
}

uint32_t save_data(Cpu& c) {
    uint32_t saved = c.r[3];
    call(c, kGlobalManagerGet);
    uint32_t manager = c.r[3];
    c.r[3] = saved;
    return manager ? rd32(manager + kSaveData) : 0;
}

bool g_hero_forced = false;
bool g_story_started = false;

void start_online_once() {
    static const bool started = (online::start_from_environment(), true);
    (void)started;
}

void force_hero(Cpu& c) {
    uint32_t data = save_data(c);
    if (!data) {
        return;
    }
    start_online_once();
    if (rd16(data + kSaveChapter) < kNewGameChapter) {
        return;
    }
    std::string chosen = settings::text("online.hero", "WP_ONLINE_HERO");
    int wanted = -1;
    for (int i = 0; i < static_cast<int>(std::size(kHeroNames)); i++) {
        if (chosen == kHeroNames[i]) {
            wanted = i;
        }
    }
    std::string kept = settings::text("online.saved_hero", nullptr);
    uint8_t now = rd8(data + kSaveHero);
    g_hero_forced = online::synced() && wanted >= 0;
    if (g_hero_forced) {
        if (kept.empty()) {
            settings::store("online.saved_hero", std::to_string(now));
        }
        if (now != wanted) {
            wr8(data + kSaveHero, static_cast<uint8_t>(wanted));
            log::write("online", "playing %s instead of hero %u from the save", kHeroNames[wanted], now);
        }
    } else if (!kept.empty()) {
        uint8_t saved = static_cast<uint8_t>(std::atoi(kept.c_str()));
        wr8(data + kSaveHero, saved);
        settings::store("online.saved_hero", "");
        log::write("online", "back to hero %u from the save", saved);
    }
}

bool coop_on() {
    return g_story_started && online::synced();
}

void swim_frame(Cpu& c, bool active);

constexpr uint32_t kSaveZone = 0x14a6;
constexpr int kArrivingFrames = 300;
uint32_t g_arriving = 0;
int g_arriving_frames = 0;

void modifiers_frame(Cpu& c, bool park) {
    start_online_once();
    if (uint32_t data = save_data(c)) {
        g_story_started = rd16(data + kSaveChapter) >= kFirstChapter;
    }
    g_in_park = park;
    uint32_t playing = park && g_hero_forced && coop_on() ? save_data(c) : 0;
    uint8_t hero = playing ? rd8(playing + kSaveHero) : 0;
    std::vector<presence::Peer> others = online::peers();
    uint8_t taken = 0;
    for (const presence::Peer& peer : others) {
        taken |= peer.pose.character < std::size(kHeroNames) ? 1u << peer.pose.character : 0;
    }
    uint8_t offered = static_cast<uint8_t>(((1u << std::size(kHeroNames)) - 1) & ~taken);
    bool hosting = std::none_of(others.begin(), others.end(), [](const presence::Peer& peer) { return peer.hosting; });
    bool may_switch = playing && (hosting || others.size() == 1) && (offered & ~(1u << hero)) != 0;
    input::set_masked_buttons((playing && !may_switch ? input::kButtonA : 0) | (coop_waiting() || coop_in_scene() ? input::kButtonPlus : 0) | coop_menu_mask());
    static int switch_frames = -1;
    static uint8_t unlocked = 0;
    if (may_switch && switch_frames < 0 && (input::held(0) & input::kButtonA) != 0) {
        unlocked = rd8(playing + kSaveHeroes);
        wr8(playing + kSaveHeroes, static_cast<uint8_t>(offered | 1u << hero));
        switch_frames = 0;
    } else if (switch_frames >= 0 && ++switch_frames > kSwitchMenuFrames && rd32(kPlayMode) == kPlayModeFree) {
        if (uint32_t data = save_data(c)) {
            wr8(data + kSaveHeroes, unlocked);
        }
        switch_frames = -1;
    }
    static int seen_hero = -1;
    if (!playing) {
        seen_hero = -1;
    } else if (hero != seen_hero) {
        if (seen_hero >= 0 && hero < std::size(kHeroNames)) {
            settings::store("online.hero", kHeroNames[hero]);
            log::write("online", "switched to %s with the game's menu", kHeroNames[hero]);
        }
        seen_hero = hero;
    }
    g_park_frame++;
    g_render_camera = park ? screen_camera(c) : 0;
    if (!park) {
        g_sound_module = 0;
        g_effect_module = 0;
        g_own_beam = 0xffffffffu;
        g_playing.clear();
        g_recent.erase(std::remove_if(g_recent.begin(), g_recent.end(), [](const RecentEvent& recent) { return recent.event.kind != kAttractionResult; }), g_recent.end());
        g_shown.valid = false;
        if (online::running()) {
            presence::Pose pose;
            pose.events = fresh_events();
            for (uint32_t i = 0; i < std::size(kHeroNames); i++) {
                pose.character = settings::text("online.hero", nullptr) == kHeroNames[i] ? i : pose.character;
            }
            uint32_t data = save_data(c);
            g_arriving = data && coop_going_to_park() ? rd8(data + kSaveZone) * 100u + rd8(data + kSaveZone + 1) : g_arriving;
            g_arriving_frames = 0;
            online::update({}, movie_playing() ? disc::current_field() : coop_going_to_park() ? g_arriving : 0, pose);
            ghosts::set_view({}, {});
        }
    }
    report_ended_sounds(c);
    if (park && online::running()) {
        uint32_t zone = disc::current_field();
        if (g_arriving == zone || ++g_arriving_frames > kArrivingFrames) {
            g_arriving = 0;
        }
        online::set_zone(g_arriving != 0 ? g_arriving : zone);
    }
    publish_player();
    bool active = g_player && rd32(g_player) == kPlayerTable && g_frames_since_move < kPlayerActiveFrames;
    puppets_frame(c, park, active);
    swim_frame(c, park && active);
    g_frames_since_move++;
    static const settings::LiveNumber gained("cheats.berries", "WP_CHEAT_BERRIES");
    static const settings::LiveNumber prices("cheats.prices", "WP_CHEAT_PRICES");
    static bool have = false;
    static int32_t last = 0;
    if (!park) {
        have = false;
        return;
    }
    uint32_t data = save_data(c);
    if (!data) {
        have = false;
        return;
    }
    uint32_t address = data + kSaveBerries;
    int32_t now = static_cast<int32_t>(rd32(address));
    if (!have) {
        have = true;
        last = now;
        return;
    }
    int32_t change = now - last;
    if (change == 0) {
        return;
    }
    int percent = change > 0 ? cheat(gained) : cheat(prices);
    int32_t scaled = static_cast<int32_t>(static_cast<int64_t>(change) * percent / 100);
    last = std::clamp(last + scaled, 0, kMaxBerries);
    if (scaled != change) {
        log::write("cheats", "berries %+d become %+d", change, scaled);
        wr32(address, static_cast<uint32_t>(last));
    }
}

void chase_step(Cpu& c, HleFunction original) {
    coop_challenge_step();
    uint32_t accessor = c.r[4];
    Chased* slot = &g_chased[0];
    for (Chased& entry : g_chased) {
        if (entry.accessor == accessor) {
            slot = &entry;
            break;
        }
        if (slot->accessor != 0 && (entry.accessor == 0 || entry.age > slot->age)) {
            slot = &entry;
        }
    }
    if (slot->accessor != accessor) {
        log::write("cheats", "accessor %08x is being chased", accessor);
    }
    slot->accessor = accessor;
    slot->age = 0;
    original(c);
}

void note_field_camera(uint32_t camera) {
    g_field_camera = camera;
}

bool ground_axes(std::array<float, 3>& right, std::array<float, 3>& back) {
    uint32_t camera = g_render_camera ? g_render_camera : g_field_camera;
    if (!camera) {
        return false;
    }
    for (auto [axis, row] : {std::pair{&right, 0u}, std::pair{&back, 2u}}) {
        float x = rdf32(camera + kCameraView + 4 * (4 * row));
        float z = rdf32(camera + kCameraView + 4 * (4 * row + 2));
        float length = std::sqrt(x * x + z * z);
        if (!(length > 0.0f)) {
            return false;
        }
        *axis = {x / length, 0.0f, z / length};
    }
    return true;
}

uint32_t shown_camera(Cpu& c) {
    return find_screen_camera(c);
}

uint32_t status_now(uint32_t player) {
    return rd32(rd32(rd32(player + kPlayerAccessor) + kStatusModule) + kStatusNow);
}

bool in_water(uint32_t player) {
    uint32_t floor = rd32(rd32(rd32(player + kPlayerAccessor) + kFieldCollisionModule) + kFloorPolygon);
    return floor >= 0x80000000u && floor < 0x81800000u && (rd16(floor + kPolygonGroups) & kSwimmerCollision);
}

bool all_swim() {
    static const settings::LiveFlag on("game.all_swim", "WP_ALL_SWIM");
    return on();
}

uint32_t guest_text(const std::string& text) {
    static std::map<std::string, uint32_t> found;
    uint32_t& at = found[text];
    if (at && std::memcmp(g_memory + (at & 0x1fffffff), text.c_str(), text.size() + 1) == 0) {
        return at;
    }
    std::string needle = '\0' + text + '\0';
    std::boyer_moore_horspool_searcher finder(needle.begin(), needle.end());
    at = 0;
    for (auto [from, to] : {std::pair{0x00000000u, 0x01800000u}, std::pair{0x10000000u, 0x14000000u}}) {
        uint8_t* hit = std::search(g_memory + from, g_memory + to, finder);
        if (hit != g_memory + to) {
            at = (static_cast<uint32_t>(hit - g_memory) + 1) | 0x80000000u;
            break;
        }
    }
    return at;
}

std::string swim_motion(const std::string& motion) {
    bool made = swim::built();
    if (motion == "Walk0" || motion == "Walk1" || motion == "Run0") {
        return made ? "AquaSwim0" : "Dash0";
    }
    if (motion == "Dash0" && made) {
        return "AquaDash0";
    }
    if (motion == "NorIdle0" || motion.rfind("Random", 0) == 0) {
        return made ? "AquaIdle0" : "ItmIdle0";
    }
    if (made && (motion == "Brake0" || motion == "Brake1")) {
        return "Aqua" + motion;
    }
    if (made && motion.size() == 7 && motion.rfind("Jump", 0) == 0 && (motion.substr(5) == "_1" || motion.substr(5) == "_2")) {
        return "AquaJump1" + motion.substr(5);
    }
    return {};
}

uint32_t lasting_effect(const std::string& shown) {
    if (shown == "AquaIdle0" || shown == "ItmIdle0") {
        return kIdleRipple;
    }
    return shown == "AquaSwim0" || shown == "AquaDash0" || shown == "Dash0" ? kSwimWake : 0;
}

void with_guest_frame(Cpu& c, const std::function<void(uint32_t)>& work) {
    Cpu saved = c;
    uint32_t frame = c.r[1] - kSwimFrame;
    wr32(frame, c.r[1]);
    c.r[1] = frame;
    work(frame);
    std::memcpy(c.r, saved.r, sizeof c.r);
    std::memcpy(c.f, saved.f, sizeof c.f);
    std::memcpy(c.ps1, saved.ps1, sizeof c.ps1);
    std::memcpy(c.cr, saved.cr, sizeof c.cr);
    c.lr = saved.lr;
    c.ctr = saved.ctr;
}

void water_effect(Cpu& c, uint32_t frame, uint32_t accessor, uint32_t id, uint32_t joint, bool lasting, float scale) {
    uint32_t sizes = frame + kSwimVectors;
    for (uint32_t i = 0; i < 3; i++) {
        wrf32(sizes + 4 * i, scale);
        wrf32(sizes + 0x10 + 4 * i, 0.0f);
        wrf32(sizes + 0x20 + 4 * i, 0.0f);
    }
    wr32(frame + kPlacedFlag - 3, lasting);
    wr32(frame + kPlacedExtra, 1);
    c.r[3] = module_at(accessor, kEffectSlot);
    c.r[4] = id;
    c.r[5] = module_at(accessor, kModelSlot);
    c.r[6] = joint;
    c.r[7] = sizes;
    c.r[8] = sizes + 0x10;
    c.r[9] = sizes + 0x20;
    c.r[10] = kWaterEffectFlags;
    call(c, kEffectPlaced);
}

void water_sound(Cpu& c, uint32_t accessor, uint32_t id) {
    uint32_t sounds = module_at(accessor, kSoundSlot);
    c.r[3] = sounds;
    c.r[4] = accessor;
    c.r[5] = id;
    c.r[6] = 0xffffffffu;
    c.r[7] = 0;
    c.r[8] = 0;
    c.f[1] = 1.0;
    c.f[2] = 1.0;
    call(c, rd32(rd32(sounds) + kPlaySoundSlot));
}

void water_effect_stop(Cpu& c, uint32_t accessor, uint32_t id, bool now) {
    uint32_t effects = module_at(accessor, kEffectSlot);
    c.r[3] = effects;
    c.r[4] = id;
    c.r[5] = now;
    call(c, rd32(rd32(effects) + kEffectStopSlot));
}

struct Swimmer {
    uint32_t player = 0;
    uint32_t accessor = 0;
    uint32_t lasting = 0;
    bool was_wet = false;
    uint32_t dive_left = 0;
    uint32_t dive_owner = 0;
    uint32_t dive_handle[2] = {};
    uint32_t dive_name = 0;
    uint32_t dive_flags = 0;
};
Swimmer g_swimmer;

void swim_like_oshawott(Cpu& c) {
    Swimmer& s = g_swimmer;
    if (!g_player || c.r[4] != rd32(g_player + kPlayerAccessor) || !c.r[6] || c.r[8] != kWholeBody ||
        rd16(g_player + kPlayerCharacter) == kOshawott || !all_swim()) {
        return;
    }
    if (s.player != g_player) {
        s = {};
        s.player = g_player;
    }
    s.accessor = c.r[4];
    std::string motion;
    for (uint32_t i = 0; i < 16 && rd8(c.r[6] + i); i++) {
        motion.push_back(static_cast<char>(rd8(c.r[6] + i)));
    }
    bool wet = in_water(g_player);
    std::string swim = wet ? swim_motion(motion) : "";
    if (s.dive_left && wet && motion.rfind("Jump", 0) != 0) {
        if (uint32_t then = guest_text(swim.empty() ? motion : swim)) {
            s.dive_name = then;
            s.dive_flags = c.r[7];
        }
        c.r[8] = 0;
        return;
    }
    s.dive_left = 0;
    bool jump = wet && motion.rfind("Jump", 0) == 0 && motion.size() > 2 && motion.substr(motion.size() - 2) == "_1";
    bool splash = wet && (!s.was_wet || motion == "Fall3");
    uint32_t dive_length = swim::length("AquaIn0");
    if (splash && !jump && motion.rfind("Jump", 0) != 0 && dive_length) {
        uint32_t then = guest_text(swim.empty() ? "AquaIdle0" : swim);
        if (uint32_t dive = guest_text("AquaIn0"); dive && then) {
            s.dive_left = dive_length;
            s.dive_owner = c.r[3];
            s.dive_handle[0] = rd32(c.r[5]);
            s.dive_handle[1] = rd32(c.r[5] + 4);
            s.dive_name = then;
            s.dive_flags = c.r[7];
            swim = "AquaIn0";
        }
    }
    s.was_wet = wet;
    uint32_t accessor = c.r[4];
    uint32_t stopping = s.lasting;
    uint32_t lasting = s.lasting = lasting_effect(swim.empty() ? motion : swim);
    if (stopping || lasting || jump || splash) {
        with_guest_frame(c, [&](uint32_t frame) {
            if (stopping) {
                water_effect_stop(c, accessor, stopping, jump);
            }
            if (splash) {
                water_effect(c, frame, accessor, kSplash, 1, false, 1.0f);
                water_effect(c, frame, accessor, kSplashRing, 2, false, 1.0f);
                water_sound(c, accessor, kSplashSound);
            }
            if (jump) {
                water_effect(c, frame, accessor, kSplash, 1, false, kJumpSplashScale);
                water_sound(c, accessor, kJumpSound);
            }
            if (lasting) {
                water_effect(c, frame, accessor, lasting, 1, true, 1.0f);
                if (lasting == kSwimWake) {
                    water_sound(c, accessor, kStrokeSound);
                }
            }
        });
    }
    if (!swim.empty()) {
        if (uint32_t name = guest_text(swim)) {
            c.r[6] = name;
        }
    }
}

void swim_frame(Cpu& c, bool active) {
    Swimmer& s = g_swimmer;
    if (!s.player) {
        return;
    }
    if (s.player != g_player) {
        s = {};
        return;
    }
    if (!active) {
        return;
    }
    if (rd32(s.accessor) < kFirstPointer || module_at(s.accessor, kEffectSlot) < kFirstPointer) {
        s = {};
        return;
    }
    if (s.lasting && !in_water(s.player)) {
        uint32_t lasting = s.lasting;
        s.lasting = 0;
        with_guest_frame(c, [&](uint32_t) { water_effect_stop(c, s.accessor, lasting, true); });
    }
    if (s.dive_left && --s.dive_left == 0 && in_water(s.player)) {
        with_guest_frame(c, [&](uint32_t frame) {
            uint32_t handle = frame + kSwimVectors;
            wr32(handle, s.dive_handle[0]);
            wr32(handle + 4, s.dive_handle[1]);
            c.r[3] = s.dive_owner;
            c.r[4] = s.accessor;
            c.r[5] = handle;
            c.r[6] = s.dive_name;
            c.r[7] = s.dive_flags;
            c.r[8] = kWholeBody;
            c.f[1] = 0.0;
            call(c, kMotionStart);
        });
    }
}

void player_move(Cpu& c, HleFunction original) {
    static const settings::LiveNumber speed("cheats.run_speed", "WP_CHEAT_RUN_SPEED");
    static const settings::LiveNumber jump("cheats.jump", "WP_CHEAT_JUMP");
    static uint32_t last_player = 0;
    static std::array<float, 3> last{};
    uint32_t player = c.r[3];
    uint32_t body = rd32(player) == kPlayerTable ? rd32(player + kPlayerBody) : 0;
    if (!body) {
        original(c);
        return;
    }
    g_player = player;
    g_frames_since_move = 0;
    if (c.lr == kWaterWallReturn && c.r[5] && all_swim()) {
        c.r[5] |= kSwimmerCollision;
        c.r[6] = status_now(player) == kStatusJump ? kJumpCollision : c.r[6] & ~kWaterCollision;
    }
    uint32_t now = body + kBodyPosition;
    start_online_once();
    static uint32_t last_followed = 0;
    if (online::running() && !puppets_owns(rd32(player + kPlayerAccessor))) {
        float distance = 0.0f;
        bool followed = g_field_camera && rd32(g_field_camera + kCameraFollowed) == rd32(player + kObjectHandle);
        if (followed) {
            last_followed = player;
            distance = -1.0f;
            g_controlled_accessor = rd32(player + kPlayerAccessor);
            g_sound_module = module_at(g_controlled_accessor, kSoundSlot);
            g_effect_module = module_at(g_controlled_accessor, kEffectSlot);
            g_controlled_position = vector_at(now);
            std::array<float, 2> push = puppets_push(g_controlled_position[0], g_controlled_position[1], g_controlled_position[2]);
            if (push[0] != 0.0f || push[1] != 0.0f) {
                wrf32(c.r[4], rdf32(c.r[4]) + push[0]);
                wrf32(c.r[4] + 8, rdf32(c.r[4] + 8) + push[1]);
            }
            uint32_t model = puppets_model_object(c, g_controlled_accessor);
            g_drawn_valid = model >= kFirstPointer;
            for (uint32_t i = 0; g_drawn_valid && i < 3; i++) {
                g_drawn[i] = rdf32(model + kDrawnPosition + 4 * kDrawnRow * i);
                g_drawn_valid = std::fabs(g_drawn[i] - g_controlled_position[i]) < kDrawnReach;
            }
            g_drawn_valid = g_drawn_valid && g_drawn != std::array<float, 3>{};
            if (g_drawn_valid && std::fabs(g_drawn[1] - g_controlled_position[1]) < kLiftReach) {
                g_drawn_lift = g_drawn[1] - g_controlled_position[1];
            }
        } else if (player == last_followed) {
            distance = -0.5f;
        } else if (g_field_camera) {
            uint32_t target = g_field_camera + kCameraTarget;
            for (uint32_t i = 0; i < 3; i++) {
                float gap = rdf32(now + 4 * i) - rdf32(target + 4 * i);
                distance += gap * gap;
            }
        }
        if (!g_shown.valid || distance < g_shown.distance) {
            uint32_t turned = body + kBodyRotation;
            std::array<float, 3> place = followed && g_drawn_valid ? g_drawn : vector_at(now);
            if (followed && !g_drawn_valid) {
                place[1] += g_drawn_lift;
            }
            g_shown = {true, distance, place, {rdf32(turned), rdf32(turned + 4), rdf32(turned + 8)}, rd16(player + kPlayerCharacter)};
        }
    }
    int run = cheat(speed);
    int rise = cheat(jump);
    uint32_t wanted = c.r[4];
    std::array<float, 3> step{};
    for (uint32_t i = 0; i < 3; i++) {
        step[i] = rdf32(wanted + 4 * i) - last[i];
    }
    bool scale = last_player == player && (run != 100 || rise != 100) && run > 0 && rise > 0 &&
                 step[0] * step[0] + step[2] * step[2] < kLongestStep * kLongestStep && std::fabs(step[1]) < kLongestStep;
    if (!scale) {
        original(c);
    } else {
        uint32_t stack = c.r[1];
        uint32_t frame = stack - kMoveFrame;
        wr32(frame, stack);
        uint32_t moved = frame + 0x10;
        for (uint32_t i = 0; i < 3; i++) {
            float k = i == 1 ? (step[i] > 0.0f ? rise / 100.0f : 1.0f) : run / 100.0f;
            wrf32(moved + 4 * i, last[i] + step[i] * k);
        }
        c.r[1] = frame;
        c.r[4] = moved;
        original(c);
        c.r[1] = stack;
    }
    for (uint32_t i = 0; i < 3; i++) {
        last[i] = rdf32(now + 4 * i);
    }
    last_player = player;
}

void motion_start(Cpu& c, HleFunction original) {
    puppets_scene_motion(c.r[4], c.r[6]);
    swim_like_oshawott(c);
    if (c.r[8] == kWholeBody && puppets_blocks_motion(c.r[4])) {
        c.r[8] = 0;
    }
    if (c.r[4] == g_controlled_accessor && c.r[6] && c.r[8] == kWholeBody) {
        std::string name;
        for (uint32_t i = 0; i < kLongestMotion && rd8(c.r[6] + i); i++) {
            name.push_back(static_cast<char>(rd8(c.r[6] + i)));
        }
        g_motion = name;
        g_motion_flags = c.r[7];
        g_motion_serial++;
    }
    original(c);
}

void sound_play(Cpu& c, HleFunction original) {
    if (c.r[3] == g_sound_module && online::running()) {
        presence::Event event;
        event.kind = 0;
        event.id = c.r[5];
        event.f1 = static_cast<float>(c.f[1]);
        event.f2 = static_cast<float>(c.f[2]);
        record(event);
        if (std::find(g_playing.begin(), g_playing.end(), event.id) == g_playing.end() && g_playing.size() < kMostPlaying) {
            g_playing.push_back(event.id);
        }
    }
    original(c);
}

void record_beam(uint32_t kind, uint32_t start, uint32_t end) {
    presence::Event event;
    event.kind = kind;
    event.offset = from_player({rdf32(start), rdf32(start + 4), rdf32(start + 8)});
    event.vector = from_player({rdf32(end), rdf32(end + 4), rdf32(end + 8)});
    record(event);
}

void beam_start(Cpu& c, HleFunction original) {
    constexpr uint32_t kThunderbolt = 0x20010005;
    bool ours = c.r[3] == g_effect_module && c.r[4] == kThunderbolt && online::running();
    if (c.r[6] == 0) {
        puppets_free_beam(c);
    }
    original(c);
    if (ours) {
        g_own_beam = c.r[3];
    }
}

void beam_set(Cpu& c, HleFunction original) {
    if (c.r[4] == g_own_beam && online::running()) {
        record_beam(6, rd32(c.r[5]), rd32(c.r[5] + 4));
    }
    original(c);
}

void beam_move(Cpu& c, HleFunction original) {
    constexpr uint32_t kBeamSendEvery = 3;
    static uint32_t moves = 0;
    if (c.r[4] == g_own_beam && online::running() && ++moves % kBeamSendEvery == 0) {
        record_beam(7, c.r[5], c.r[6]);
    }
    original(c);
}

void beam_stop(Cpu& c, HleFunction original) {
    if (c.r[4] == g_own_beam && online::running()) {
        presence::Event event;
        event.kind = 8;
        record(event);
        g_own_beam = 0xffffffffu;
    }
    original(c);
}

void minimap_update(Cpu& c, HleFunction original) {
    constexpr uint32_t kMapState = 0x30;
    constexpr uint32_t kMapClosed = 4;
    constexpr uint32_t kMapZone = 0x20;
    constexpr uint32_t kMapScaleX = 0x24;
    constexpr uint32_t kMapScaleZ = 0x28;
    constexpr uint32_t kZoneOriginX = 0x8;
    constexpr uint32_t kZoneOriginZ = 0xc;
    constexpr uint32_t kSlotIds = 0x3c;
    constexpr uint32_t kSlotPanes = 0x40;
    constexpr uint32_t kSlotBytes = 8;
    constexpr uint32_t kFreeSlot = 0xffff;
    constexpr uint32_t kPaneX = 0x2c;
    constexpr uint32_t kPaneY = 0x30;
    constexpr uint32_t kPaneFlags = 0xbb;
    constexpr uint8_t kPaneShown = 1;
    constexpr uint32_t kPaneMaterial = 0x28;
    constexpr uint32_t kDarkGreen = 0x12;
    constexpr uint32_t kDarkBlue = 0x14;
    constexpr uint32_t kBrightRed = 0x18;
    constexpr float kMapHalf = 80.0f;
    constexpr int kSlots = 5;
    static uint32_t marked_map = 0;
    static bool marked[kSlots] = {};
    uint32_t map = c.r[3];
    original(c);
    uint32_t state = rd8(map + kMapState);
    uint32_t zone_data = rd32(map + kMapZone);
    if (state == 0 || state == kMapClosed || !zone_data) {
        return;
    }
    if (map != marked_map) {
        marked_map = map;
        std::fill(std::begin(marked), std::end(marked), false);
    }
    std::vector<presence::Peer> peers;
    if (online::running()) {
        uint32_t zone = disc::current_field();
        for (const presence::Peer& peer : online::peers()) {
            if (peer.zone != 0 && peer.zone == zone) {
                peers.push_back(peer);
            }
        }
    }
    size_t next = 0;
    for (int slot = kSlots - 1; slot >= 0; slot--) {
        uint32_t entry = map + kSlotBytes * slot;
        uint32_t pane = rd32(entry + kSlotPanes);
        if (rd16(entry + kSlotIds) != kFreeSlot) {
            if (marked[slot] && pane) {
                uint32_t material = rd32(pane + kPaneMaterial);
                wr16(material + kBrightRed, 0xff);
                wr16(material + kDarkGreen, 0);
                wr16(material + kDarkBlue, 0);
            }
            marked[slot] = false;
            continue;
        }
        if (!pane) {
            continue;
        }
        if (next < peers.size()) {
            const presence::Peer& peer = peers[next++];
            wrf32(pane + kPaneX, -kMapHalf + (peer.position[0] - rdf32(zone_data + kZoneOriginX)) * rdf32(map + kMapScaleX));
            wrf32(pane + kPaneY, kMapHalf - (peer.position[2] - rdf32(zone_data + kZoneOriginZ)) * rdf32(map + kMapScaleZ));
            wr8(pane + kPaneFlags, rd8(pane + kPaneFlags) | kPaneShown);
            uint32_t color = online::player_color(peer.id);
            uint32_t material = rd32(pane + kPaneMaterial);
            wr16(material + kBrightRed, (color >> 16) & 0xff);
            wr16(material + kDarkGreen, (color >> 8) & 0xff);
            wr16(material + kDarkBlue, color & 0xff);
            marked[slot] = true;
        } else if (marked[slot]) {
            wr8(pane + kPaneFlags, rd8(pane + kPaneFlags) & ~kPaneShown);
            uint32_t material = rd32(pane + kPaneMaterial);
            wr16(material + kBrightRed, 0xff);
            wr16(material + kDarkGreen, 0);
            wr16(material + kDarkBlue, 0);
            marked[slot] = false;
        }
    }
}

void sound_stop(Cpu& c, HleFunction original) {
    if (g_sound_module && c.r[5] == rd32(g_sound_module + kSoundOwner) && online::running()) {
        presence::Event event;
        event.kind = 4;
        event.id = c.r[4];
        event.b = c.r[6];
        record(event);
    }
    original(c);
}

void sound_stop_all(Cpu& c, HleFunction original) {
    if (g_sound_module && c.r[4] == rd32(g_sound_module + kSoundOwner) && online::running()) {
        presence::Event event;
        event.kind = 5;
        event.b = c.r[5];
        record(event);
    }
    original(c);
}

void hide_fire_in_water(Cpu& c) {
    if ((c.r[4] - kFireEffects <= 2 || c.r[4] == kFireCharge) && g_player && all_swim() && c.r[3] == module_at(rd32(g_player + kPlayerAccessor), kEffectSlot) &&
        in_water(g_player)) {
        c.r[4] = kNoEffect;
    }
}

void effect_at(Cpu& c, HleFunction original) {
    if (c.r[3] == g_effect_module && online::running()) {
        presence::Event event;
        event.kind = 1;
        event.id = c.r[4];
        event.offset = from_player(vector_at(c.r[5]));
        event.vector = vector_at(c.r[6]);
        event.f1 = rdf32(c.r[7]);
        record(event);
    }
    original(c);
}

void note_effect_stop(Cpu& c, uint32_t slot) {
    if (c.r[3] == g_effect_module && online::running()) {
        presence::Event event;
        event.kind = 3;
        event.id = c.r[4];
        event.a = slot;
        event.b = c.r[5];
        record(event);
    }
}

void effect_on(Cpu& c, HleFunction original) {
    hide_fire_in_water(c);
    if (c.r[3] == g_effect_module && online::running()) {
        presence::Event event;
        event.kind = 2;
        event.id = c.r[4];
        event.a = c.r[6];
        event.b = c.r[7];
        event.c = c.r[8];
        event.f1 = static_cast<float>(c.f[1]);
        event.f2 = static_cast<float>(c.f[2]);
        record(event);
    }
    original(c);
}

void effect_placed(Cpu& c, HleFunction original) {
    hide_fire_in_water(c);
    if (c.r[3] == g_effect_module && online::running()) {
        std::array<float, 3> scale = vector_at(c.r[9]);
        presence::Event event;
        event.kind = 9;
        event.id = c.r[4];
        event.a = c.r[6] | rd8(c.r[1] + kPlacedFlag) << kPlacedFlagShift;
        event.b = c.r[10];
        event.c = rd32(c.r[1] + kPlacedExtra);
        event.offset = vector_at(c.r[7]);
        event.vector = vector_at(c.r[8]);
        event.f1 = scale[0];
        event.f2 = scale[1];
        record(event);
    }
    original(c);
}

void shot_start(Cpu& c, HleFunction original) {
    if (g_controlled_accessor && c.r[3] == module_at(g_controlled_accessor, kShotSlot) && online::running()) {
        presence::Event event;
        event.kind = 10;
        event.id = c.r[4];
        event.a = c.r[7];
        event.offset = from_player(vector_at(c.r[5]));
        event.vector = vector_at(c.r[6]);
        record(event);
    }
    original(c);
}

void shot_effect_at(Cpu& c, HleFunction original) {
    uint32_t age = c.r[3] + kShotAge;
    if (rd32(c.r[4] + kShotEffectAge) != 0 || rd32(age) != 1 || !puppets_shot_starting(c.r[5])) {
        original(c);
        return;
    }
    wr32(age, 0);
    original(c);
    wr32(age, 1);
}

constexpr uint32_t kLifeTable = 0x80445e40;
constexpr uint32_t kLifeDamage = 0x800b01c0;
constexpr uint32_t kLifeNow = 0x8;
constexpr uint32_t kLifeMost = 0xc;
bool g_applying_shared = false;

void send_attraction_result(uint32_t attraction, uint32_t score) {
    presence::Event event;
    event.kind = kAttractionResult;
    event.a = attraction;
    event.b = score;
    record(event);
}

void apply_shared_damage(Cpu& c, uint32_t life, float damage, float most, float after) {
    if (!g_in_park || life < kFirstPointer || life >= kPastPointers || rd32(life) != kLifeTable || !(damage > 0.0f && damage < 1e6f) || rdf32(life + kLifeMost) != most) {
        log::write("online", "shared hit of %g on %08x has no match here", damage, life);
        return;
    }
    float behind = rdf32(life + kLifeNow) - after;
    if (behind > damage && behind < 1e6f) {
        log::write("online", "shared hit of %g on %08x catches up to %g", damage, life, after);
        damage = behind;
    }
    Cpu kept = c;
    c.r[3] = life;
    c.f[1] = damage;
    g_applying_shared = true;
    call(c, kLifeDamage);
    g_applying_shared = false;
    c = kept;
    log::write("online", "shared hit of %g on %08x", damage, life);
}

void life_damage(Cpu& c, HleFunction original) {
    if (g_applying_shared) {
        original(c);
        return;
    }
    static const settings::LiveNumber dealt("cheats.damage_dealt", "WP_CHEAT_DAMAGE_DEALT");
    static const settings::LiveNumber taken("cheats.damage_taken", "WP_CHEAT_DAMAGE_TAKEN");
    bool hurt = g_player && rd32(g_player) == kPlayerTable && rd32(rd32(g_player + kPlayerAccessor) + kAccessorLife) == c.r[3];
    int percent = hurt ? cheat(taken) : cheat(dealt);
    double damage = c.f[1];
    double scale = percent >= 0 ? percent / 100.0 : 1.0;
    if (hard_mode() && g_in_park) {
        scale *= hurt ? kHardDamage : 1.0 / kHardLife;
        if (!hurt) {
            note_fighter(c.r[3]);
        }
    }
    int players = g_in_park && !hurt && !coop_alone() ? coop_players_here() : 1;
    if (players > 1) {
        scale /= players;
    }
    if (scale != 1.0) {
        c.f[1] = static_cast<float>(damage * scale);
        log::write("cheats", "damage %s %g becomes %g", hurt ? "taken" : "dealt", damage, c.f[1]);
    }
    if (players > 1 && c.f[1] > 0.0 && rd32(c.r[3]) == kLifeTable) {
        presence::Event event;
        event.kind = kSharedDamage;
        event.id = c.r[3];
        event.f1 = c.f[1];
        event.f2 = rdf32(c.r[3] + kLifeMost);
        event.offset[0] = std::max(0.0f, rdf32(c.r[3] + kLifeNow) - static_cast<float>(c.f[1]));
        record(event);
    }
    original(c);
}

void kinetic_energy_update(Cpu& c, HleFunction original) {
    static const settings::LiveNumber speed("cheats.chase_speed", "WP_CHEAT_CHASE_SPEED");
    int percent = cheat(speed);
    uint32_t energy = c.r[3];
    bool chasing = chased(c.r[4]);
    float k = chasing && percent > 0 ? percent / 100.0f : 1.0f;
    int players = chasing && g_in_park && !coop_alone() ? coop_players_here() : 1;
    if (players > 1) {
        k *= 1.0f + kChasePerPlayer * static_cast<float>(players - 1);
    }
    if (hard_mode() && g_in_park && (chasing || fighting(c.r[4]))) {
        k *= kHardSpeed;
        static uint32_t last_sped = 0;
        if (last_sped != c.r[4]) {
            last_sped = c.r[4];
            log::write("cheats", "hard mode: accessor %08x moves faster", c.r[4]);
        }
    }
    if (k == 1.0f) {
        original(c);
        return;
    }
    std::array<uint32_t, kSpeedFields.size()> saved{};
    for (size_t i = 0; i < kSpeedFields.size(); i++) {
        uint32_t field = energy + kSpeedFields[i];
        saved[i] = rd32(field);
        if (kSpeedFields[i] != kTopSpeed || rdf32(field) > 0.0f) {
            wrf32(field, rdf32(field) * k);
        }
    }
    original(c);
    for (size_t i = 0; i < kSpeedFields.size(); i++) {
        wr32(energy + kSpeedFields[i], saved[i]);
    }
}

}
