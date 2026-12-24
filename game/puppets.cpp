#include "puppets.h"
#include "coop_rules.h"
#include "attractions.h"
#include "coop_world.h"
#include "modifiers.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include "wp/disc.h"
#include "wp/log.h"
#include "wp/memory.h"
#include "wp/online.h"
#include "wp/settings.h"

namespace wp::game {

namespace {

constexpr uint32_t kManagerOffset = 0x3630;
constexpr uint32_t kCreate = 0x800d1650;
constexpr uint32_t kLoadModel = 0x800fd030;
constexpr uint32_t kSetKind = 0x800fed60;
constexpr uint32_t kSpawnParameters = 0x800ca7d0;
constexpr uint32_t kSetup = 0x800fc220;
constexpr uint32_t kAccessor = 0x800c5af0;
constexpr uint32_t kMakeHandle = 0x800d56a0;
constexpr uint32_t kFreeHandle = 0x800c64c0;
constexpr uint32_t kPlayMotion = 0x800c6c50;
constexpr uint32_t kUnregister = 0x800d8040;
constexpr uint32_t kDestroy = 0x800d3d30;
constexpr uint32_t kPokemonTable = 0x8044f740;
constexpr const char* kWait = "NorIdle0";
constexpr const char* kRun = "Run0";
constexpr uint32_t kReadySlot = 0xc;
constexpr uint32_t kModelSlot = 0x2c;
constexpr uint32_t kPostureSlot = 0x40;
constexpr uint32_t kPositionSlot = 0x54;
constexpr uint32_t kRotationSlot = 0x60;
constexpr uint32_t kShowSlot = 0x70;
constexpr uint32_t kHideReasons = 0x81;
constexpr uint32_t kCameraTest = 0x82;
constexpr uint32_t kCameraHidden = 0x83;
constexpr uint32_t kRefreshSlot = 0xd0;
constexpr uint32_t kShowForReason = 0xcc;
constexpr uint32_t kReasonCount = 8;
constexpr uint32_t kObjectHandle = 0x4;
constexpr uint32_t kObjectState = 0x18;
constexpr uint8_t kSearchable = 4;
constexpr uint8_t kNotSearchable = 3;
constexpr std::array<uint32_t, 4> kHeroSpecies = {204, 207, 205, 206};
constexpr uint32_t kCharacterKind = 4;
constexpr uint32_t kSceneManager = 0x804bae98;
constexpr uint32_t kSceneChanging = 0x2c;
constexpr uint32_t kFrameSize = 0x400;
constexpr uint32_t kParameters = 0x100;
constexpr uint32_t kHandleSpace = 0x20;
constexpr int kLoadPatience = 900;
constexpr int kCharacterPatience = 3;
constexpr int kRemoveCooldown = 2;
constexpr int kMissingCooldown = 60;
constexpr uint32_t kModelNames = 0x800fcef0;
constexpr uint32_t kResources = 0x80072700;
constexpr uint32_t kCopyText = 0x804065b4;
constexpr uint32_t kResourcePools = 4;
constexpr uint32_t kPoolSize = 0x24;
constexpr uint32_t kPoolLookup = 0x14;
constexpr uint32_t kFindSlot = 0x24;
constexpr uint32_t kResourceKey = 0x30;
constexpr uint32_t kResourceKeyName = 0x38;
constexpr uint32_t kFindOnDisc = 0x802abf00;
constexpr uint32_t kModelNameSize = 0x2a;
constexpr uint32_t kModelNameCount = 4;
constexpr uint32_t kLoadFile = 0x800169f0;
constexpr uint32_t kFileReady = 0x80017290;
constexpr uint32_t kReleaseFile = 0x80017a30;
constexpr uint32_t kReactionSystem = 0x3618;
constexpr uint32_t kReactionsWaiting = 0x40;
constexpr uint32_t kReactionsActive = 0x48;
constexpr uint32_t kReactionHandle = 0x4;
constexpr uint32_t kReactionNodes = 0x50;
constexpr uint32_t kReactionFreeSlots = 0x54;
constexpr uint32_t kReactionFreeHead = 0x5c;
constexpr uint32_t kReactionUsed = 0x5e;
constexpr uint32_t kReactionNodeSize = 0x24;
constexpr uint32_t kFieldPool = 3;
constexpr uint32_t kLoadStackFirst = 0x8;
constexpr uint32_t kLoadStackSecond = 0xc;
constexpr int kReportEvery = 1200;
constexpr double kShownBehind = 0.08;
constexpr double kClockRelax = 0.0002;
constexpr size_t kKeptSnapshots = 32;
constexpr float kTeleport = 30.0f;
constexpr float kSpike = 8.0f;
constexpr float kRunning = 0.06f;
constexpr int kSettleFrames = 3;
constexpr uint32_t kMotionKeepsCurrent = 8;
constexpr float kGroundLift = 0.5f;
constexpr float kBodyDrift = 4.0f;
constexpr float kBaseAgree = 0.5f;
constexpr float kBodyNear = 4.0f;
constexpr float kFollowSlack = 0.25f;
constexpr float kModelOff = 3.0f;
constexpr float kSceneCrowd = 3.0f;
constexpr float kSceneGap = 3.5f;
constexpr float kSceneStepBack = 1.0f;
constexpr uint32_t kReplacedReason = 6;
constexpr float kPushReach = 2.2f;
constexpr float kPushHeight = 2.0f;
constexpr float kPushShare = 0.5f;
constexpr float kPushStep = 0.45f;
constexpr uint32_t kNameSpace = 0x200;
constexpr uint32_t kHitSlot = 0x68;
constexpr uint32_t kJostleSlot = 0x5c;
constexpr uint32_t kSetHittable = 0x3c;
constexpr uint32_t kSetPushable = 0x6c;
constexpr uint32_t kSoundSlot = 0x38;
constexpr uint32_t kEffectSlot = 0x3c;
constexpr uint32_t kPlaySound = 0x60;
constexpr uint32_t kEffectAt = 0x60;
constexpr uint32_t kEffectOn = 0x70;
constexpr uint32_t kEffectPlaced = 0x78;
constexpr uint32_t kShotSlot = 0xa0;
constexpr uint32_t kShotStart = 0x8009d920;
constexpr uint32_t kShotModes = 6;
constexpr uint32_t kShotTable = 0x74;
constexpr uint32_t kShotTableRoom = 0x78;
constexpr uint32_t kShotTableFirst = 0x7c;
constexpr uint32_t kShotTableCount = 0x80;
constexpr uint32_t kShotEntrySize = 12;
constexpr uint32_t kShotsAtOnce = 4;
constexpr uint32_t kNoShot = 0xffffffffu;
constexpr uint32_t kFindObject = 0x800d4c30;
constexpr uint32_t kObjectManager = 0xffffc9d0;
constexpr uint32_t kPlacedFlag = 0xb;
constexpr uint32_t kPlacedExtra = 0xc;
constexpr uint32_t kPlacedFlagShift = 16;
constexpr uint32_t kPlacedJoint = 0xffff;
constexpr uint32_t kEventPoint = 0x240;
constexpr uint32_t kEventVector = 0x250;
constexpr uint32_t kEventScale = 0x260;
constexpr uint32_t kEffectManager = 0x800769e0;
constexpr uint32_t kModelObject = 0xc;
constexpr uint32_t kLocalMatrix = 0xc;
constexpr uint32_t kWorldMatrix = 0x3c;
constexpr uint32_t kNoBeam = 0xffffffffu;
constexpr uint32_t kBeamEffect = 0x20010005;
constexpr uint32_t kBeamCreate = 0x58;
constexpr uint32_t kBeamSet = 0x8005dbd0;
constexpr uint32_t kBeamMove = 0x8005dc40;
constexpr uint32_t kBeamStop = 0x8005dde0;
constexpr uint32_t kSmallPool = 0x70;
constexpr uint32_t kSmallEntry = 0x40;
constexpr uint32_t kLargePool = 0x84;
constexpr uint32_t kLargeEntry = 0xa8;
constexpr int kBeamPatience = 60;
constexpr uint32_t kPoolNext = 8;
constexpr uint32_t kPoolHead = 0x10;
constexpr uint32_t kPoolEnd = 0xffff;
constexpr uint32_t kSmallSlots = 0x6c;
constexpr uint32_t kLargeSlots = 0x80;
constexpr uint32_t kBeamSlots = 0x150;
constexpr uint32_t kKeepEffects = 16;
constexpr uint32_t kBeamNow = 1;
constexpr uint32_t kBeamCount = 4;
constexpr uint32_t kEffectManagerObject = 0x804c6b84;
constexpr uint32_t kBeamSize = 0x4c4;
constexpr uint32_t kArrayHeader = 0x10;
constexpr uint32_t kAllocate = 0x8000dc00;
constexpr uint32_t kArrayNew = 0x803ff560;
constexpr uint32_t kBeamMake = 0x80063d10;
constexpr uint32_t kBeamUnmake = 0x80063d50;
constexpr uint32_t kPoolData = 4;
constexpr uint32_t kPoolCount = 0xc;
constexpr uint32_t kPoolUsed = 0x12;
constexpr uint32_t kEffectGroups = 0x24;
constexpr uint32_t kGroupMatches = 0x80062570;
constexpr uint32_t kStopOneSound = 0x64;
constexpr uint32_t kStopAllSounds = 0x68;
constexpr uint32_t kLongestFade = 600;
constexpr uint32_t kMostJoints = 0x100;
constexpr std::array<uint32_t, 5> kStopSlots = {0xa4, 0xa8, 0x98, 0x9c, 0xc0};
constexpr uint32_t kFirstPointer = 0x80000000;

struct Puppet {
    uint32_t peer = 0;
    uint32_t object = 0;
    uint32_t handle = 0;
    uint32_t species = 0;
    const char* motion = nullptr;
    uint32_t serial = 0;
    uint32_t last_event = 0;
    uint32_t beam = 0xffffffffu;
    int beam_age = 0;
    uint32_t sequence = 0;
    double clock_gap = 0.0;
    std::vector<presence::Snapshot> snapshots;
    bool heard = false;
    bool ready = false;
    int age = 0;
    int changed = 0;
    std::array<float, 3> position{};
    uint32_t accessor = 0;
    std::array<float, 3> base{};
    std::array<float, 3> pending_base{};
    std::array<float, 3> base_written{};
    float body_height = 0.0f;
    bool base_known = false;
    int unstepped = 0;
    int off_logged = 0;
    std::array<float, 3> wanted{};
    std::array<float, 3> seen_world{};
    std::array<float, 3> seen_local{};
    std::array<float, 3> last_local{};
    uint32_t model_object = 0;
    uint32_t drawn_at = 0;
    bool stepped = false;
    std::array<uint8_t, 0x100> watched{};
    bool watching = false;
};

std::vector<Puppet> g_puppets;
uint32_t g_zone = 0;
int g_cooldown = 0;
int g_idle = 0;
constexpr int kPausedFrames = 10;
constexpr int kNeverStepped = 180;
bool g_starting_motion = false;
constexpr uint32_t kModelResource = 0xe8;
constexpr uint32_t kWorldMatrices = 0xec;
constexpr uint32_t kModelMagic = 0x4d444c30;
constexpr uint32_t kModelNodes = 0x14;
constexpr uint32_t kNodeMatrix = 0x10;
constexpr uint32_t kMostNodes = 64;
constexpr const char* kSceneHero = "Pikachu";
constexpr std::array<const char*, 4> kSceneNames = {"Pikachu", "Mijumaru", "Tsutarja", "Pokabu"};
uint32_t g_places_accessor = 0;
uint32_t g_places_model = 0;
uint32_t g_places_resource = 0;
uint32_t g_places_node = 0;
uint32_t g_scene_pikachu = 0;
uint32_t g_scene_pikachu_table = 0;
bool g_pikachu_replaced = false;
std::vector<uint32_t> g_scene_order;
std::array<bool, kSceneNames.size()> g_scene_actors{};
int g_places_idle = 0;
constexpr int kPlacesPatience = 120;
bool g_scene_shown = false;
std::array<float, 3> g_scene_place{};
std::array<float, 3> g_scene_way{};

uint32_t guest(Cpu& c, uint32_t function, uint32_t a, uint32_t b = 0, uint32_t d = 0, uint32_t e = 0) {
    c.r[3] = a;
    c.r[4] = b;
    c.r[5] = d;
    c.r[6] = e;
    call(c, function);
    return c.r[3];
}

std::vector<uint32_t> g_new_shots;
std::vector<uint32_t> g_starting_shots;

bool knows_shot(uint32_t shots, uint32_t id) {
    uint32_t table = rd32(shots + kShotTable);
    uint32_t room = rd32(shots + kShotTableRoom);
    uint32_t first = rd32(shots + kShotTableFirst);
    uint32_t count = rd32(shots + kShotTableCount);
    if (table < kFirstPointer || room == 0 || count > room) {
        return false;
    }
    for (uint32_t i = 0; i < count; i++) {
        if (rd32(table + (first + i) % room * kShotEntrySize) == id) {
            return true;
        }
    }
    if (count == room) {
        return false;
    }
    uint32_t entry = table + (first + count) % room * kShotEntrySize;
    wr32(entry, id);
    wr32(entry + 4, kShotsAtOnce);
    wr32(entry + 8, 0);
    wr32(shots + kShotTableCount, count + 1);
    return true;
}

uint32_t method(Cpu& c, uint32_t object, uint32_t slot, uint32_t b = 0) {
    return guest(c, rd32(rd32(object) + slot), object, b);
}

bool alive(const Puppet& puppet) {
    return rd32(puppet.object) == kPokemonTable && rd32(puppet.object + kObjectHandle) == puppet.handle && rd8(puppet.object + kObjectState) >= 2 && rd8(puppet.object + kObjectState) <= 4;
}

bool g_making_beam = false;

uint32_t free_slots(uint32_t manager, uint32_t pool, uint32_t enough) {
    uint32_t next = rd32(manager + pool + kPoolNext);
    uint32_t slot = rd16(manager + pool + kPoolHead);
    uint32_t count = 0;
    while (slot != kPoolEnd && count < enough) {
        count++;
        slot = rd16(next + slot * 2);
    }
    return count;
}

bool room_for_effect(uint32_t manager) {
    return free_slots(manager, kSmallSlots, kKeepEffects + 1) > kKeepEffects && free_slots(manager, kLargeSlots, kKeepEffects + 1) > kKeepEffects;
}

bool beam_alive(uint32_t manager, uint32_t beam) {
    if (beam == kNoBeam) {
        return false;
    }
    uint32_t index = (beam >> 16) & 0x7fff;
    uint32_t entry = beam >> 31 ? rd32(manager + kLargePool) + index * kLargeEntry : rd32(manager + kSmallPool) + index * kSmallEntry;
    return rd32(entry + 8) == beam;
}

void stop_beam(Cpu& c, Puppet& puppet, uint32_t how = 0) {
    uint32_t manager = guest(c, kEffectManager, 0);
    if (beam_alive(manager, puppet.beam)) {
        guest(c, kBeamStop, manager, puppet.beam, how);
    }
    puppet.beam = kNoBeam;
}

void forget_reactions(Cpu& c, uint32_t handle) {
    uint32_t reactions = rd32(c.r[13] - kReactionSystem);
    if (reactions < kFirstPointer) {
        return;
    }
    for (uint32_t list : {kReactionsWaiting, kReactionsActive}) {
        uint32_t link = reactions + list;
        while (uint32_t node = rd32(link)) {
            if (rd32(node + kReactionHandle) != handle) {
                link = node;
                continue;
            }
            wr32(link, rd32(node));
            uint32_t index = (node - rd32(reactions + kReactionNodes)) / kReactionNodeSize;
            wr16(rd32(reactions + kReactionFreeSlots) + index * 2, rd16(reactions + kReactionFreeHead));
            wr16(reactions + kReactionFreeHead, static_cast<uint16_t>(index));
            wr16(reactions + kReactionUsed, static_cast<uint16_t>(rd16(reactions + kReactionUsed) - 1));
        }
    }
}

void remove(Cpu& c, Puppet& puppet) {
    if (alive(puppet)) {
        stop_beam(c, puppet);
        uint32_t sounds = method(c, guest(c, kAccessor, puppet.object), kSoundSlot);
        guest(c, rd32(rd32(sounds) + kStopAllSounds), sounds, 0);
        uint32_t manager = rd32(c.r[13] - kManagerOffset);
        guest(c, kUnregister, manager, puppet.handle);
        forget_reactions(c, puppet.handle);
        guest(c, kDestroy, manager, puppet.handle);
    }
}

void write_name(uint32_t at, const char* text) {
    uint32_t i = 0;
    do {
        wr8(at + i, static_cast<uint8_t>(text[i]));
    } while (text[i++] != 0);
}

void play(Cpu& c, Puppet& puppet, const char* motion, uint32_t frame) {
    if (puppet.motion == motion) {
        return;
    }
    uint32_t handle = frame + kHandleSpace;
    guest(c, kMakeHandle, handle, rd32(c.r[13] - kManagerOffset), puppet.handle, 0);
    g_starting_motion = true;
    write_name(frame + kNameSpace, motion);
    guest(c, kPlayMotion, handle, frame + kNameSpace, 0);
    g_starting_motion = false;
    guest(c, kFreeHandle, handle, 0xffffffffu);
    puppet.motion = motion;
}

void finish(Cpu& c, Puppet& puppet, const presence::Peer& peer, uint32_t frame) {
    uint32_t parameters = frame + kParameters;
    guest(c, kSpawnParameters, parameters, 0);
    for (uint32_t i = 0; i < 3; i++) {
        wrf32(parameters + 8 + 4 * i, peer.position[i]);
    }
    guest(c, kSetup, puppet.object, parameters);
    uint32_t accessor = guest(c, kAccessor, puppet.object);
    method(c, method(c, accessor, kModelSlot), kShowSlot, 1);
    puppet.position = peer.position;
    puppet.ready = true;
    play(c, puppet, kWait, frame);
    log::write("online", "showing %s as a character", peer.name.c_str());
}

bool effect_loaded(Cpu& c, uint32_t id) {
    c.r[3] = 0;
    call(c, kEffectManager);
    for (uint32_t group = rd32(c.r[3] + kEffectGroups); group; group = rd32(group)) {
        if (guest(c, kGroupMatches, group, id >> 16) == 1) {
            return true;
        }
    }
    return false;
}

void replay(Cpu& c, Puppet& puppet, const presence::Peer& peer, uint32_t accessor, uint32_t frame) {
    uint32_t newest = puppet.last_event;
    for (const presence::Event& event : peer.pose.events) {
        if (!puppet.heard || static_cast<int32_t>(event.serial - puppet.last_event) <= 0) {
            if (static_cast<int32_t>(event.serial - newest) > 0) {
                newest = event.serial;
            }
            continue;
        }
        if (static_cast<int32_t>(event.serial - newest) > 0) {
            newest = event.serial;
        }
        if (event.kind == kSharedHit || event.kind == kAttractionResult || event.kind == kSharedWin || event.kind == kSharedStep) {
            continue;
        }
        if (event.kind == 10) {
            uint32_t shots = method(c, accessor, kShotSlot);
            if (shots && event.a < kShotModes && knows_shot(shots, event.id) && room_for_effect(guest(c, kEffectManager, 0))) {
                uint32_t point = frame + kEventPoint;
                uint32_t way = frame + kEventVector;
                for (uint32_t i = 0; i < 3; i++) {
                    wrf32(point + 4 * i, puppet.position[i] + event.offset[i]);
                    wrf32(way + 4 * i, event.vector[i]);
                }
                c.r[7] = event.a;
                uint32_t shot = guest(c, kShotStart, shots, event.id, point, way);
                uint32_t shot_object = shot == kNoShot ? 0 : guest(c, kFindObject, rd32(c.r[13] + kObjectManager), shot);
                if (shot_object) {
                    g_new_shots.push_back(guest(c, kAccessor, shot_object));
                }
            }
            continue;
        }
        if (event.kind == 9) {
            uint32_t joint = event.a & kPlacedJoint;
            if (joint < kMostJoints && event.c < kFirstPointer && effect_loaded(c, event.id) && room_for_effect(guest(c, kEffectManager, 0))) {
                uint32_t point = frame + kEventPoint;
                uint32_t turn = frame + kEventVector;
                uint32_t scale = frame + kEventScale;
                for (uint32_t i = 0; i < 3; i++) {
                    wrf32(point + 4 * i, event.offset[i]);
                    wrf32(turn + 4 * i, event.vector[i]);
                    wrf32(scale + 4 * i, i == 0 ? event.f1 : event.f2);
                }
                uint32_t effects = method(c, accessor, kEffectSlot);
                wr8(frame + kPlacedFlag, static_cast<uint8_t>(event.a >> kPlacedFlagShift));
                wr32(frame + kPlacedExtra, event.c);
                c.r[7] = point;
                c.r[8] = turn;
                c.r[9] = scale;
                c.r[10] = event.b < kFirstPointer ? event.b : 0;
                guest(c, rd32(rd32(effects) + kEffectPlaced), effects, event.id, method(c, accessor, kModelSlot), joint);
            }
            continue;
        }
        if (event.kind >= 6) {
            puppet.beam_age = 0;
            if (event.kind == 8) {
                stop_beam(c, puppet);
                continue;
            }
            bool finite = true;
            for (int i = 0; i < 3; i++) {
                finite = finite && std::isfinite(event.offset[i]) && std::isfinite(event.vector[i]);
            }
            if (!finite || !effect_loaded(c, kBeamEffect)) {
                continue;
            }
            uint32_t start = frame + kEventPoint;
            uint32_t end = frame + kEventVector;
            uint32_t ends = frame + kEventScale;
            for (uint32_t i = 0; i < 3; i++) {
                wrf32(start + 4 * i, puppet.position[i] + event.offset[i]);
                wrf32(end + 4 * i, puppet.position[i] + event.vector[i]);
            }
            uint32_t manager = guest(c, kEffectManager, 0);
            if (event.kind == 6) {
                stop_beam(c, puppet);
                if (free_slots(manager, kBeamSlots, 2) < 2 || !room_for_effect(manager)) {
                    continue;
                }
                uint32_t effects = method(c, accessor, kEffectSlot);
                g_making_beam = true;
                puppet.beam = guest(c, rd32(rd32(effects) + kBeamCreate), effects, kBeamEffect, start, 0);
                g_making_beam = false;
                if (beam_alive(manager, puppet.beam)) {
                    wr32(ends, start);
                    wr32(ends + 4, end);
                    guest(c, kBeamSet, manager, puppet.beam, ends);
                } else {
                    puppet.beam = kNoBeam;
                }
            } else if (beam_alive(manager, puppet.beam)) {
                guest(c, kBeamMove, manager, puppet.beam, start, end);
            }
            continue;
        }
        if (event.kind == 4 || event.kind == 5) {
            uint32_t sounds = method(c, accessor, kSoundSlot);
            uint32_t fade = event.b <= kLongestFade ? event.b : 0;
            if (event.kind == 5) {
                guest(c, rd32(rd32(sounds) + kStopAllSounds), sounds, fade);
            } else {
                guest(c, rd32(rd32(sounds) + kStopOneSound), sounds, event.id, fade);
            }
            continue;
        }
        if (event.kind == 3) {
            bool known = std::find(kStopSlots.begin(), kStopSlots.end(), event.a) != kStopSlots.end();
            bool plain = (event.id < kFirstPointer || event.id == 0xffffffffu) && (event.b < kFirstPointer || event.b == 0xffffffffu);
            if (known && plain) {
                uint32_t effects = method(c, accessor, kEffectSlot);
                guest(c, rd32(rd32(effects) + event.a), effects, event.id, event.b);
            }
            continue;
        }
        if (event.kind != 0 && (!effect_loaded(c, event.id) || (event.kind == 2 && event.a >= kMostJoints) || !room_for_effect(guest(c, kEffectManager, 0)))) {
            continue;
        }
        uint32_t point = frame + kEventPoint;
        uint32_t vector = frame + kEventVector;
        uint32_t scale = frame + kEventScale;
        for (uint32_t i = 0; i < 3; i++) {
            wrf32(point + 4 * i, puppet.position[i] + event.offset[i]);
            wrf32(vector + 4 * i, event.vector[i]);
            wrf32(scale + 4 * i, event.f1);
        }
        uint32_t module = method(c, accessor, event.kind == 0 ? kSoundSlot : kEffectSlot);
        uint32_t table = rd32(module);
        if (event.kind == 0) {
            c.r[7] = 0;
            c.r[8] = 0;
            static const settings::LiveNumber volume("online.volume", "WP_ONLINE_VOLUME");
            int percent = volume();
            if (percent <= 0) {
                continue;
            }
            c.f[1] = event.f1 * percent / 100.0f;
            c.f[2] = event.f2;
            guest(c, rd32(table + kPlaySound), module, accessor, event.id, 0xffffffffu);
        } else if (event.kind == 1) {
            c.r[7] = scale;
            guest(c, rd32(table + kEffectAt), module, event.id, point, vector);
        } else {
            uint32_t model = method(c, accessor, kModelSlot);
            c.r[7] = event.b;
            c.r[8] = event.c;
            c.f[1] = event.f1;
            c.f[2] = event.f2;
            guest(c, rd32(table + kEffectOn), module, event.id, model, event.a);
        }
    }
    puppet.last_event = newest;
    puppet.heard = true;
}

void note_changes(Puppet& puppet, uint32_t model) {
    static std::array<uint8_t, 0x100> notes{};
    static int lines = 0;
    std::array<uint8_t, 0x100> now{};
    for (uint32_t i = 0; i < 0x40; i++) {
        now[i] = rd8(puppet.object + i);
    }
    for (uint32_t i = 0x40; i < 0x100; i++) {
        now[i] = rd8(model + 0x40 + i);
    }
    if (puppet.watching) {
        for (uint32_t i = 0; i < 0x100 && lines < 400; i++) {
            if (now[i] != puppet.watched[i] && notes[i] < 6) {
                notes[i]++;
                lines++;
                log::write("online", "player %s %+#x: %02x -> %02x", i < 0x40 ? "object" : "model", i < 0x40 ? i : 0x40 + i, puppet.watched[i], now[i]);
            }
        }
    }
    puppet.watched = now;
    puppet.watching = true;
}

void keep_shown(Cpu& c, uint32_t shown_model) {
    method(c, shown_model, kShowSlot, 1);
    for (uint32_t reason = 0; reason < kReasonCount; reason++) {
        if (rd8(shown_model + kHideReasons) >> reason & 1) {
            guest(c, rd32(rd32(shown_model) + kShowForReason), shown_model, 1, reason);
        }
    }
    wr8(shown_model + kCameraTest, 0);
    if (rd8(shown_model + kHideReasons) != 0 || rd8(shown_model + kCameraHidden) != 0) {
        wr8(shown_model + kHideReasons, 0);
        wr8(shown_model + kCameraHidden, 0);
        method(c, shown_model, kRefreshSlot);
    }
}

std::string guest_text(uint32_t at, uint32_t longest) {
    std::string text;
    for (uint32_t i = 0; i < longest && rd8(at + i) != 0; i++) {
        text.push_back(static_cast<char>(rd8(at + i)));
    }
    return text;
}

void find_scene_places(Cpu& c) {
    uint32_t model = rd32(method(c, g_places_accessor, kModelSlot) + kModelObject);
    g_places_accessor = 0;
    g_places_model = 0;
    uint32_t resource = model >= kFirstPointer ? rd32(model + kModelResource) : 0;
    if (resource < kFirstPointer || rd32(resource) != kModelMagic) {
        return;
    }
    uint32_t nodes = resource + rd32(resource + kModelNodes);
    g_scene_actors = {};
    std::string names;
    for (uint32_t i = 1; i <= std::min(rd32(nodes + 4), kMostNodes); i++) {
        uint32_t entry = nodes + 8 + 16 * i;
        std::string name = guest_text(nodes + rd32(entry + 8), 32);
        names += " " + name;
        for (size_t hero = 0; hero < kSceneNames.size(); hero++) {
            if (name.compare(0, std::strlen(kSceneNames[hero]), kSceneNames[hero]) != 0) {
                continue;
            }
            g_scene_actors[hero] = true;
            if (std::strcmp(kSceneNames[hero], kSceneHero) == 0) {
                g_places_model = model;
                g_places_resource = resource;
                g_places_node = rd32(nodes + rd32(entry + 12) + kNodeMatrix);
            }
        }
    }
    g_places_idle = 0;
    log::write("online", "scene places:%s", names.c_str());
}

bool scene_place(Cpu& c) {
    if (g_places_accessor != 0) {
        find_scene_places(c);
    }
    bool scene = coop_in_scene();
    g_places_idle = scene ? 0 : g_places_idle + 1;
    if (g_places_model != 0 && (g_places_idle > kPlacesPatience || rd32(g_places_model + kModelResource) != g_places_resource || rd32(g_places_resource) != kModelMagic)) {
        g_places_model = 0;
    }
    uint32_t matrices = g_places_model != 0 && scene ? rd32(g_places_model + kWorldMatrices) : 0;
    if (matrices < kFirstPointer) {
        return false;
    }
    uint32_t matrix = matrices + 48 * g_places_node;
    for (uint32_t i = 0; i < 3; i++) {
        g_scene_place[i] = rdf32(matrix + 16 * i + 12);
        g_scene_way[i] = rdf32(matrix + 16 * i + 8);
    }
    float length = std::hypot(g_scene_way[0], g_scene_way[2]);
    if (!std::isfinite(length) || length < 1e-3f || !std::isfinite(g_scene_place[0] + g_scene_place[1] + g_scene_place[2])) {
        return false;
    }
    g_scene_way = {g_scene_way[0] / length, 0.0f, g_scene_way[2] / length};
    return true;
}

std::vector<presence::Peer> scene_players(std::vector<presence::Peer> players) {
    presence::Peer own;
    own.id = online::own_id();
    online::own_state(own.name, own.pose.character, own.zone);
    players.push_back(own);
    std::sort(players.begin(), players.end(), [](const presence::Peer& a, const presence::Peer& b) { return coop_place(a.id) < coop_place(b.id); });
    g_pikachu_replaced = std::none_of(players.begin(), players.end(), [](const presence::Peer& player) { return player.pose.character == 0; });
    players.erase(std::remove_if(players.begin(), players.end(), [](const presence::Peer& player) { return player.pose.character >= kSceneNames.size() || g_scene_actors[player.pose.character]; }), players.end());
    g_pikachu_replaced = g_pikachu_replaced && !players.empty();
    g_scene_order.clear();
    for (presence::Peer& player : players) {
        player.position = g_scene_place;
        g_scene_order.push_back(player.id);
    }
    return players;
}

void show_scene_pikachu(Cpu& c, bool starting = false) {
    if (g_scene_pikachu == 0) {
        return;
    }
    uint32_t model = rd32(g_scene_pikachu) == g_scene_pikachu_table ? method(c, g_scene_pikachu, kModelSlot) : 0;
    if (model < kFirstPointer) {
        g_scene_pikachu = 0;
        return;
    }
    bool shown = !(g_pikachu_replaced && (g_scene_shown || starting));
    if (((rd8(model + kHideReasons) >> kReplacedReason & 1) == 0) != shown) {
        guest(c, rd32(rd32(model) + kShowForReason), model, shown ? 1 : 0, kReplacedReason);
        log::write("online", shown ? "Pikachu is shown in the scene" : "a player takes the place of Pikachu in the scene");
    }
}

presence::Snapshot beside_scene_hero(uint32_t player) {
    size_t slot = static_cast<size_t>(std::find(g_scene_order.begin(), g_scene_order.end(), player) - g_scene_order.begin());
    bool leads = g_pikachu_replaced && slot == 0;
    slot -= g_pikachu_replaced && !leads ? 1 : 0;
    float side = leads ? 0.0f : (slot % 2 == 0 ? 1.0f : -1.0f) * kSceneGap * static_cast<float>(1 + slot / 2);
    float behind = leads ? 0.0f : kSceneStepBack;
    presence::Snapshot shown;
    shown.position = {g_scene_place[0] - g_scene_way[2] * side - g_scene_way[0] * behind, g_scene_place[1], g_scene_place[2] + g_scene_way[0] * side - g_scene_way[2] * behind};
    shown.rotation = {0.0f, std::atan2(g_scene_way[0], g_scene_way[2]) * 57.29578f, 0.0f};
    return shown;
}

void follow(Cpu& c, Puppet& puppet, const presence::Peer& peer, uint32_t frame) {
    uint32_t accessor = guest(c, kAccessor, puppet.object);
    puppet.accessor = accessor;
    uint32_t shown_model = method(c, accessor, kModelSlot);
    note_changes(puppet, shown_model);
    keep_shown(c, shown_model);
    uint32_t posture = method(c, accessor, kPostureSlot);
    uint32_t position = method(c, posture, kPositionSlot);
    puppet.drawn_at = position;
    uint32_t rotation = method(c, posture, kRotationSlot);
    double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    if (peer.sequence != puppet.sequence) {
        double sent = peer.pose.sent_ms / 1000.0;
        double gap_now = now - sent;
        puppet.clock_gap = puppet.snapshots.empty() ? gap_now : std::min(gap_now, puppet.clock_gap + kClockRelax);
        if (!puppet.snapshots.empty() && sent < puppet.snapshots.back().time) {
            puppet.snapshots.clear();
            puppet.clock_gap = gap_now;
        }
        puppet.sequence = peer.sequence;
        if (puppet.snapshots.empty() || sent > puppet.snapshots.back().time) {
            presence::add_snapshot(puppet.snapshots, {sent, peer.position, peer.pose.rotation}, kKeptSnapshots, kSpike);
        }
    }
    presence::Snapshot shown = presence::snapshot_at(puppet.snapshots, now - puppet.clock_gap - kShownBehind, kTeleport);
    std::array<float, 3> hero = hero_position();
    std::array<float, 3> right{};
    std::array<float, 3> back{};
    float hero_dx = shown.position[0] - hero[0];
    float hero_dz = shown.position[2] - hero[2];
    if (g_scene_shown) {
        shown = beside_scene_hero(puppet.peer);
    } else if (coop_talking() && coop_in_scene() && peer.pose.waiting == presence::kWaitingScene && hero_dx * hero_dx + hero_dz * hero_dz < kSceneCrowd * kSceneCrowd && ground_axes(right, back)) {
        const auto& peers = online::peers();
        int slot = static_cast<int>(std::count_if(peers.begin(), peers.end(), [&](const presence::Peer& other) { return other.id < peer.id; }));
        float side = (slot % 2 == 0 ? 1.0f : -1.0f) * kSceneGap * static_cast<float>(1 + slot / 2);
        for (int i : {0, 2}) {
            shown.position[i] = hero[i] + right[i] * side - back[i] * kSceneStepBack;
        }
    }
    float distance = 0.0f;
    for (int i = 0; i < 3; i++) {
        float gap = shown.position[i] - puppet.position[i];
        distance += i == 1 ? 0.0f : gap * gap;
    }
    distance = std::sqrt(distance);
    if (puppet.base_known && std::fabs(puppet.base[1] - shown.position[1]) > kBodyDrift) {
        puppet.base[1] = shown.position[1] + kGroundLift;
    }
    puppet.body_height = puppet.base_known ? puppet.base[1] : shown.position[1] + kGroundLift;
    for (uint32_t i = 0; i < 3; i++) {
        puppet.position[i] = shown.position[i];
        wrf32(position + 4 * i, i == 1 ? puppet.body_height : puppet.position[i]);
        wrf32(rotation + 4 * i, shown.rotation[i]);
    }
    if (++puppet.age % kReportEvery == 1) {
        log::write("online", "%s shown at %.1f %.1f %.1f, packet %u", peer.name.c_str(), shown.position[0], shown.position[1], shown.position[2], peer.sequence);
    }
    uint32_t model_object = rd32(method(c, accessor, kModelSlot) + kModelObject);
    if (model_object != 0) {
        float world[3];
        float local[3];
        bool fresh = true;
        for (uint32_t r = 0; r < 3; r++) {
            world[r] = rdf32(model_object + kWorldMatrix + 4 * (4 * r + 3));
            local[r] = rdf32(model_object + kLocalMatrix + 4 * (4 * r + 3));
            fresh = fresh && std::isfinite(world[r]);
        }
        float off = 0.0f;
        float body = 0.0f;
        for (int r = 0; r < 3; r++) {
            off += (world[r] - puppet.wanted[r]) * (world[r] - puppet.wanted[r]);
            body += local[r] * local[r];
        }
        off = std::sqrt(off);
        if (puppet.base_known && fresh && off > kModelOff && world[1] != local[1] && puppet.age - puppet.off_logged > kReportEvery / 4) {
            puppet.off_logged = puppet.age;
            log::write("online", "%s model %.1f away from where it should be, %.1f from its body; world %.1f %.1f %.1f local %.1f %.1f %.1f base %.1f %.1f %.1f wanted %.1f %.1f %.1f", peer.name.c_str(), off, std::sqrt(body), world[0], world[1], world[2], local[0], local[1], local[2], puppet.base[0], puppet.base[1], puppet.base[2], puppet.wanted[0], puppet.wanted[1], puppet.wanted[2]);
        }
        bool world_still = true;
        bool ours = true;
        bool moved = false;
        for (uint32_t r = 0; r < 3; r++) {
            world_still = world_still && world[r] == puppet.seen_world[r];
            ours = ours && local[r] == puppet.seen_local[r];
            moved = moved || puppet.seen_local[r] != puppet.last_local[r];
        }
        bool recomputed = !(world_still && ours && moved);
        for (uint32_t r = 0; r < 3; r++) {
            puppet.seen_world[r] = world[r];
        }
        if (fresh && recomputed && (world[0] != 0.0f || world[1] != 0.0f || world[2] != 0.0f) && (world[0] != local[0] || world[1] != local[1] || world[2] != local[2])) {
            std::array<float, 3> sample{};
            float change = 0.0f;
            float agree = 0.0f;
            float body_now = 0.0f;
            float body_before = 0.0f;
            for (uint32_t r = 0; r < 3; r++) {
                sample[r] = world[r] - local[r];
                change += std::fabs(sample[r] - puppet.base[r]);
                agree += std::fabs(sample[r] - puppet.pending_base[r]);
                body_now += std::fabs(sample[r] - shown.position[r]);
                body_before += std::fabs(sample[r] - puppet.wanted[r]);
            }
            if (!puppet.base_known || change <= kBaseAgree || agree <= kBaseAgree || std::min(body_now, body_before) <= kBodyNear) {
                for (uint32_t r = 0; r < 3; r++) {
                    puppet.base_written[r] = puppet.base_known ? puppet.wanted[r] : shown.position[r];
                }
                puppet.base = sample;
                puppet.base_known = true;
            }
            puppet.pending_base = sample;
        }
        puppet.model_object = model_object;
        puppet.last_local = puppet.seen_local;
        if (puppet.base_known) {
            puppet.wanted = shown.position;
            for (uint32_t r = 0; r < 3; r++) {
                bool follows = r != 1 && std::fabs(puppet.base[r] - puppet.base_written[r]) <= kFollowSlack;
                puppet.seen_local[r] = follows ? puppet.base_written[r] - puppet.base[r] : shown.position[r] - puppet.base[r];
                wrf32(model_object + kLocalMatrix + 4 * (4 * r + 3), puppet.seen_local[r]);
            }
        } else {
            puppet.seen_local = {local[0], local[1], local[2]};
        }
    }
    replay(c, puppet, peer, accessor, frame);
    if (puppet.beam != kNoBeam && ++puppet.beam_age > kBeamPatience) {
        stop_beam(c, puppet);
    }
    method(c, method(c, accessor, kHitSlot), kSetHittable, 0);
    method(c, method(c, accessor, kJostleSlot), kSetPushable, 0);
    if (g_scene_shown) {
        puppet.serial = peer.pose.motion_serial - 1;
    }
    if (g_scene_shown || peer.pose.motion.empty()) {
        play(c, puppet, distance > kRunning && puppet.age > kSettleFrames ? kRun : kWait, frame);
    } else if (peer.pose.motion_serial != puppet.serial) {
        puppet.serial = peer.pose.motion_serial;
        uint32_t name = frame + kNameSpace;
        write_name(name, peer.pose.motion.c_str());
        uint32_t handle = frame + kHandleSpace;
        guest(c, kMakeHandle, handle, rd32(c.r[13] - kManagerOffset), puppet.handle, 0);
        g_starting_motion = true;
        guest(c, kPlayMotion, handle, name, puppet.motion ? peer.pose.motion_flags & ~kMotionKeepsCurrent : peer.pose.motion_flags);
        g_starting_motion = false;
        guest(c, kFreeHandle, handle, 0xffffffffu);
        puppet.motion = nullptr;
    }
}

struct Requested {
    std::string name;
    uint32_t handle;
};

std::vector<Requested> g_requested;

std::vector<uint32_t> g_releasing;

void release_requested(Cpu& c) {
    for (const Requested& request : g_requested) {
        g_releasing.push_back(request.handle);
    }
    g_requested.clear();
    uint32_t resources = guest(c, kResources, 0);
    g_releasing.erase(std::remove_if(g_releasing.begin(), g_releasing.end(), [&](uint32_t handle) {
        if (guest(c, kFileReady, resources, handle) != 1) {
            return false;
        }
        guest(c, kReleaseFile, resources, handle, 1, 0);
        return true;
    }), g_releasing.end());
}

bool model_files_present(Cpu& c, uint32_t species, uint32_t frame, uint32_t zone) {
    uint32_t names = frame + kNameSpace;
    guest(c, kModelNames, species, names, 0);
    uint32_t resources = guest(c, kResources, 0);
    for (uint32_t i = 0; i < kModelNameCount; i++) {
        uint32_t name = names + i * kModelNameSize;
        if (rd8(name) == 0 || static_cast<int32_t>(guest(c, kFindOnDisc, name)) >= 0) {
            continue;
        }
        guest(c, kCopyText, resources + kResourceKeyName, name);
        bool loaded = false;
        for (uint32_t pool = 0; pool < kResourcePools && !loaded; pool++) {
            uint32_t lookup = rd32(resources) + pool * kPoolSize + kPoolLookup;
            loaded = guest(c, rd32(rd32(lookup) + kFindSlot), lookup, resources + kResourceKey) != 0;
        }
        std::string missing;
        for (uint32_t at = name; rd8(at) != 0 && at < name + kModelNameSize; at++) {
            missing += static_cast<char>(rd8(at));
        }
        auto request = std::find_if(g_requested.begin(), g_requested.end(), [&](const Requested& r) { return r.name == missing; });
        if (request == g_requested.end() && loaded) {
            continue;
        }
        if (request == g_requested.end()) {
            wr32(c.r[1] + kLoadStackFirst, 0);
            wr32(c.r[1] + kLoadStackSecond, 0);
            c.r[7] = 1;
            c.r[8] = 1;
            c.r[9] = 0;
            c.r[10] = 0;
            uint32_t handle = guest(c, kLoadFile, resources, name, kFieldPool, 1);
            g_requested.push_back({missing, handle});
            log::write("online", "field %04u loads %s for other players (%08x)", zone, missing.c_str(), handle);
            return false;
        }
        if (guest(c, kFileReady, resources, request->handle) == 1) {
            continue;
        }
        return false;
    }
    return true;
}

void step(Cpu& c, bool active, uint32_t frame) {
    g_starting_shots.swap(g_new_shots);
    g_new_shots.clear();
    if (scene_changing()) {
        return;
    }
    uint32_t zone = disc::current_field();
    if (zone != g_zone) {
        for (Puppet& puppet : g_puppets) {
            remove(c, puppet);
        }
        g_puppets.clear();
        for (const Requested& request : g_requested) {
            g_releasing.push_back(request.handle);
        }
        g_requested.clear();
        g_zone = zone;
    }
    static bool was_active = true;
    static int active_notes = 0;
    g_scene_shown = scene_place(c);
    active = active || g_scene_shown;
    if (active != was_active && !g_puppets.empty() && active_notes < 100) {
        active_notes++;
        log::write("online", active ? "player moves again after %d frames" : "player stopped moving", g_idle);
    }
    was_active = active;
    if (!active) {
        g_idle++;
        for (Puppet& puppet : g_puppets) {
            if (puppet.ready && alive(puppet)) {
                keep_shown(c, method(c, guest(c, kAccessor, puppet.object), kModelSlot));
            }
        }
        return;
    }
    g_idle = 0;
    std::vector<presence::Peer> peers = online::running() ? online::peers() : std::vector<presence::Peer>{};
    peers.erase(std::remove_if(peers.begin(), peers.end(), [&](const presence::Peer& peer) { return peer.zone == 0 || peer.zone != zone || peer.pose.character >= kHeroSpecies.size() || (!g_scene_shown && peer.position == std::array<float, 3>{}); }), peers.end());
    if (g_scene_shown && !peers.empty()) {
        peers = scene_players(std::move(peers));
    } else {
        g_scene_order.clear();
    }
    show_scene_pikachu(c);
    for (auto puppet = g_puppets.begin(); puppet != g_puppets.end();) {
        auto peer = std::find_if(peers.begin(), peers.end(), [&](const presence::Peer& entry) { return entry.id == puppet->peer; });
        bool stale = !alive(*puppet);
        puppet->changed = peer != peers.end() && kHeroSpecies[peer->pose.character] != puppet->species ? puppet->changed + 1 : 0;
        bool unwanted = peer == peers.end() || puppet->changed > kCharacterPatience;
        bool stuck = !puppet->ready && ++puppet->age > kLoadPatience;
        if (!stale && !stuck && unwanted && !puppet->ready) {
            if (method(c, puppet->object, kReadySlot) == 1) {
                finish(c, *puppet, peer != peers.end() ? *peer : presence::Peer{}, frame);
            }
            ++puppet;
            continue;
        }
        bool wrong = unwanted || stuck;
        bool paused = puppet->ready && ++puppet->unstepped > (puppet->stepped ? kPausedFrames : kNeverStepped);
        wrong = wrong || paused;
        if (stale || wrong) {
            const char* reason = stale ? "its object was replaced" : peer == peers.end() ? "it left this zone" : puppet->changed > kCharacterPatience ? "it changed hero" : paused ? "the game stopped updating it" : "its model did not load";
            log::write("online", "removing a player: %s", reason);
            if (!stale) {
                remove(c, *puppet);
                g_cooldown = kRemoveCooldown;
            }
            puppet = g_puppets.erase(puppet);
            continue;
        }
        if (puppet->ready) {
            follow(c, *puppet, *peer, frame);
        } else if (method(c, puppet->object, kReadySlot) == 1) {
            finish(c, *puppet, *peer, frame);
        }
        ++puppet;
    }
    if (g_cooldown > 0) {
        g_cooldown--;
        return;
    }
    for (const presence::Peer& peer : peers) {
        if (std::any_of(g_puppets.begin(), g_puppets.end(), [&](const Puppet& puppet) { return puppet.peer == peer.id; })) {
            continue;
        }
        Puppet puppet;
        puppet.peer = peer.id;
        puppet.species = kHeroSpecies[peer.pose.character];
        if (!model_files_present(c, puppet.species, frame, zone)) {
            g_cooldown = kMissingCooldown;
            continue;
        }
        puppet.object = guest(c, kCreate, rd32(c.r[13] - kManagerOffset), 1, puppet.species);
        if (puppet.object) {
            puppet.handle = rd32(puppet.object + kObjectHandle);
            guest(c, kLoadModel, puppet.object, puppet.species, 0);
            guest(c, kSetKind, puppet.object, kCharacterKind);
            g_puppets.push_back(puppet);
        } else {
            g_cooldown = kMissingCooldown;
        }
        break;
    }
}

}

std::array<float, 2> puppets_push(float x, float y, float z) {
    std::array<float, 2> push{};
    if (!coop_on() || coop_in_scene() || coop_talk_holds()) {
        return push;
    }
    for (const Puppet& puppet : g_puppets) {
        if (!puppet.ready || online::own_id() < puppet.peer || std::fabs(puppet.position[1] - y) > kPushHeight) {
            continue;
        }
        float dx = x - puppet.position[0];
        float dz = z - puppet.position[2];
        float apart = std::hypot(dx, dz);
        if (apart >= kPushReach) {
            continue;
        }
        float step = std::min((kPushReach - apart) * kPushShare, kPushStep);
        if (apart < 1e-2f) {
            dx = std::cos(static_cast<float>(online::own_id() % 628) * 0.01f);
            dz = std::sin(static_cast<float>(online::own_id() % 628) * 0.01f);
        } else {
            step /= apart;
        }
        push[0] += dx * step;
        push[1] += dz * step;
    }
    return push;
}

bool puppets_position(uint32_t peer, std::array<float, 3>& position) {
    for (const Puppet& puppet : g_puppets) {
        if (puppet.peer == peer && puppet.ready) {
            position = puppet.position;
            return true;
        }
    }
    return false;
}

bool puppets_number(uint32_t number) {
    return std::any_of(g_puppets.begin(), g_puppets.end(), [&](const Puppet& puppet) { return puppet.handle == number; });
}

bool puppets_effect_loaded(Cpu& c, uint32_t id) {
    return effect_loaded(c, id);
}

bool puppets_shot_starting(uint32_t accessor) {
    return std::find(g_starting_shots.begin(), g_starting_shots.end(), accessor) != g_starting_shots.end() ||
           std::find(g_new_shots.begin(), g_new_shots.end(), accessor) != g_new_shots.end();
}

bool puppets_blocks_motion(uint32_t accessor) {
    return !g_starting_motion && std::any_of(g_puppets.begin(), g_puppets.end(), [&](const Puppet& puppet) { return puppet.ready && puppet.accessor == accessor; });
}

bool puppets_owns(uint32_t accessor) {
    return accessor != 0 && std::any_of(g_puppets.begin(), g_puppets.end(), [&](const Puppet& puppet) { return puppet.accessor == accessor; });
}

uint32_t puppets_model_object(Cpu& c, uint32_t accessor) {
    Cpu saved = c;
    uint32_t stack = c.r[1];
    c.r[1] = stack - kFrameSize;
    wr32(c.r[1], stack);
    uint32_t model_object = rd32(method(c, accessor, kModelSlot) + kModelObject);
    std::memcpy(c.r, saved.r, sizeof c.r);
    std::memcpy(c.f, saved.f, sizeof c.f);
    std::memcpy(c.ps1, saved.ps1, sizeof c.ps1);
    std::memcpy(c.cr, saved.cr, sizeof c.cr);
    c.lr = saved.lr;
    c.ctr = saved.ctr;
    return model_object;
}

void puppets_skip_in_search(Cpu& c, HleFunction original) {
    std::vector<uint32_t> hidden;
    for (const Puppet& puppet : g_puppets) {
        if (alive(puppet) && rd8(puppet.object + kObjectState) == kSearchable) {
            wr8(puppet.object + kObjectState, kNotSearchable);
            hidden.push_back(puppet.object);
        }
    }
    original(c);
    for (uint32_t object : hidden) {
        wr8(object + kObjectState, kSearchable);
    }
}

void puppets_widen_beams(Cpu& c, HleFunction original) {
    uint32_t manager = c.r[3];
    uint32_t heap = c.r[4];
    original(c);
    uint32_t result = c.r[3];
    uint32_t pool = manager + kBeamSlots;
    c.r[3] = kArrayHeader + kBeamSize * kBeamCount;
    c.r[4] = heap;
    call(c, kAllocate);
    uint32_t block = c.r[3];
    c.r[3] = block;
    c.r[4] = kBeamMake;
    c.r[5] = kBeamUnmake;
    c.r[6] = kBeamSize;
    c.r[7] = kBeamCount;
    call(c, kArrayNew);
    uint32_t data = c.r[3];
    c.r[3] = 2 * kBeamCount;
    c.r[4] = heap;
    call(c, kAllocate);
    uint32_t next = c.r[3];
    if (block != 0 && data != 0 && next != 0) {
        for (uint32_t i = 0; i < kBeamCount; i++) {
            wr16(next + 2 * i, static_cast<uint16_t>(i + 1 < kBeamCount ? i + 1 : kPoolEnd));
        }
        wr32(pool + kPoolData, data);
        wr32(pool + kPoolNext, next);
        wr32(pool + kPoolCount, kBeamCount);
        wr16(pool + kPoolHead, 0);
        wr16(pool + kPoolUsed, 0);
        log::write("online", "room for %u Thunderbolt beams", kBeamCount);
    }
    c.r[3] = result;
}

void puppets_free_beam(Cpu& c) {
    bool held = std::any_of(g_puppets.begin(), g_puppets.end(), [](const Puppet& puppet) { return puppet.beam != kNoBeam; });
    if (g_making_beam || !held || free_slots(kEffectManagerObject, kBeamSlots, 1) > 0) {
        return;
    }
    Cpu saved = c;
    for (Puppet& puppet : g_puppets) {
        stop_beam(c, puppet, kBeamNow);
    }
    std::memcpy(c.r, saved.r, sizeof c.r);
    std::memcpy(c.f, saved.f, sizeof c.f);
    std::memcpy(c.ps1, saved.ps1, sizeof c.ps1);
    std::memcpy(c.cr, saved.cr, sizeof c.cr);
    c.lr = saved.lr;
    c.ctr = saved.ctr;
}

bool scene_changing() {
    return rd8(kSceneManager + kSceneChanging) != 0;
}

void puppets_scene_change(Cpu& c) {
    if ((g_puppets.empty() && g_requested.empty() && g_releasing.empty()) || !scene_changing()) {
        return;
    }
    Cpu saved = c;
    uint32_t stack = c.r[1];
    c.r[1] = stack - kFrameSize;
    wr32(c.r[1], stack);
    for (Puppet& puppet : g_puppets) {
        remove(c, puppet);
    }
    g_puppets.clear();
    release_requested(c);
    g_cooldown = kRemoveCooldown;
    std::memcpy(c.r, saved.r, sizeof c.r);
    std::memcpy(c.f, saved.f, sizeof c.f);
    std::memcpy(c.ps1, saved.ps1, sizeof c.ps1);
    std::memcpy(c.cr, saved.cr, sizeof c.cr);
    c.lr = saved.lr;
    c.ctr = saved.ctr;
}

void puppets_scene_motion(Cpu& c, uint32_t accessor, uint32_t name) {
    if (name == 0 || rd8(name) != 'C' || rd8(name + 1) != 'h') {
        return;
    }
    std::string text = guest_text(name, 64);
    if (text.find("PokePos") != std::string::npos) {
        g_places_accessor = accessor;
    } else if (text.find(kSceneHero) != std::string::npos) {
        g_scene_pikachu = accessor;
        g_scene_pikachu_table = rd32(accessor);
        if (!online::running() || (g_places_accessor == 0 && g_places_model == 0)) {
            return;
        }
        std::string own_name;
        uint32_t own_hero = 0;
        uint32_t zone = 0;
        online::own_state(own_name, own_hero, zone);
        std::vector<presence::Peer> peers = online::peers();
        g_pikachu_replaced = own_hero != 0 && std::none_of(peers.begin(), peers.end(), [&](const presence::Peer& peer) { return peer.zone == zone && peer.pose.character == 0; });
        Cpu saved = c;
        c.r[1] -= kFrameSize;
        wr32(c.r[1], saved.r[1]);
        show_scene_pikachu(c, true);
        c = saved;
    }
}

void puppets_character_stop(Cpu& c, HleFunction original) {
    constexpr uint32_t kDestroyReturns[] = {0x800c3590, 0x800c35b0};
    constexpr uint32_t kStopPending = 0x1c;
    bool destroyed = std::find(std::begin(kDestroyReturns), std::end(kDestroyReturns), c.lr) != std::end(kDestroyReturns);
    bool ours = std::any_of(g_puppets.begin(), g_puppets.end(), [&](const Puppet& puppet) { return puppet.ready && puppet.object == c.r[3] && alive(puppet); });
    if (ours && !destroyed) {
        wr8(c.r[3] + kStopPending, 0);
        return;
    }
    original(c);
}

void puppets_visibility_step(Cpu& c, HleFunction original) {
    for (Puppet& puppet : g_puppets) {
        if (puppet.object == c.r[3]) {
            puppet.unstepped = 0;
            puppet.stepped = true;
            if (puppet.drawn_at != 0) {
                for (uint32_t i = 0; i < 3; i++) {
                    wrf32(puppet.drawn_at + 4 * i, i == 1 ? puppet.body_height : puppet.position[i]);
                }
            }
            if (puppet.base_known && puppet.model_object != 0) {
                for (uint32_t r = 0; r < 3; r++) {
                    wrf32(puppet.model_object + kLocalMatrix + 4 * (4 * r + 3), puppet.seen_local[r]);
                }
            }
        }
    }
    original(c);
}

void puppets_frame(Cpu& c, bool park, bool active) {
    if (!park) {
        g_puppets.clear();
        g_new_shots.clear();
        g_starting_shots.clear();
        g_places_accessor = 0;
        g_places_model = 0;
        g_scene_pikachu = 0;
        g_scene_shown = false;
        g_zone = 0;
        return;
    }
    if (g_puppets.empty() && !online::running()) {
        return;
    }
    Cpu saved = c;
    uint32_t stack = c.r[1];
    uint32_t frame = stack - kFrameSize;
    wr32(frame, stack);
    c.r[1] = frame;
    step(c, active, frame);
    std::memcpy(c.r, saved.r, sizeof c.r);
    std::memcpy(c.f, saved.f, sizeof c.f);
    std::memcpy(c.ps1, saved.ps1, sizeof c.ps1);
    std::memcpy(c.cr, saved.cr, sizeof c.cr);
    c.lr = saved.lr;
    c.ctr = saved.ctr;
}

}
