#include "addresses.h"
#include "coop_world.h"
#include "attractions.h"
#include "coop.h"
#include "coop_rules.h"
#include "coop_steps.h"
#include "modifiers.h"
#include "puppets.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <string>
#include <vector>

#include "wp/disc.h"
#include "wp/log.h"
#include "wp/memory.h"
#include "wp/online.h"

namespace wp::game {

namespace {

using namespace address;

constexpr uint32_t kObjectManager = 0xffffc9d0;
constexpr uint32_t kOwnerSlot = 0x20;
constexpr uint32_t kDamageSlot = 0x6c;
constexpr uint32_t kPostureSlot = 0x40;
constexpr uint32_t kPositionSlot = 0x54;
constexpr uint32_t kWarpSlot = 0x5c;
constexpr uint32_t kCollisionSlot = 0x4c;
constexpr uint32_t kCollisionWarpSlot = 0x88;
constexpr uint32_t kRotationSlot = 0x60;
constexpr uint32_t kObjectNumber = 0x4;
constexpr uint32_t kObjectKind = 0x8;
constexpr uint32_t kObjectState = 0x18;
constexpr uint32_t kRunning = 4;
constexpr uint32_t kShotKind = 7;
constexpr uint32_t kNobody = 0xffffffffu;
constexpr uint32_t kFrame = 0x100;
constexpr uint32_t kMostObjects = 400;
// Around the tables of functions of both versions.
constexpr uint32_t kFirstTable = 0x8040u << 16;
constexpr uint32_t kPastTable = 0x8048u << 16;
constexpr uint32_t kFirstPointer = 0x80000000;
constexpr uint32_t kPastPointers = 0x81800000;
constexpr uint32_t kSetStatusSlot = 0x54;
constexpr uint32_t kStatusNow = 0x8;
constexpr uint32_t kStatusOwner = 0x20;
constexpr uint32_t kStarting = 0;
constexpr uint32_t kChallenging = 1;
constexpr uint32_t kWon = 2;
constexpr int kWinPatience = 600;
constexpr uint16_t kAttackLesson = 590;
constexpr uint32_t kAttackTeacher = 0x10050000;
constexpr uint32_t kHitFlags = 0xc;
constexpr uint32_t kThunder = 0x8;
constexpr uint32_t kThunderFlags = 0x20;
constexpr uint32_t kAttackFlags = 0xff;
constexpr uint32_t kOtherHeroAttacks = 0x2 | 0x4 | 0x10;
constexpr float kNpcStill = 0.004f;
constexpr float kNpcTurned = 0.2f;
constexpr int kNpcSettles = 20;
constexpr uint32_t kNpcFresh = 30;
constexpr float kNpcClose = 0.08f;
constexpr float kNpcFar = 12.0f;
constexpr float kNpcCatchUp = 0.5f;
constexpr float kNpcAhead = 0.3f;
constexpr float kNpcFastest = 80.0f;
constexpr uint64_t kLeadWait = 60;
constexpr float kStepsPerSecond = 60.0f;
constexpr float kNpcDelay = 0.05f;
constexpr float kNpcLift = 0.2f;
constexpr float kTalkReach = 8.0f;
constexpr uint32_t kMotionHandle = 0x20;
constexpr uint32_t kMotionName = 0x40;
constexpr uint8_t kMotionKeepsCurrent = 8;
constexpr uint8_t kMotionFlags = 0x1f;
constexpr uint8_t kMotionStep = 0x20;
constexpr const char* kMotionNames[] = {"NorIdle0", "NorIdle1", "Walk0", "Run0", "AquaIdle0", "AquaSwim0", "Fly0", "FlyIdle0", "Random00", "Random01", "Random02", "Random10", "Random90",
                                        "Jump0_0", "Jump0_1", "Jump0_2", "Jump0_3", "Fall0", "Surprised0", "Caution0_1", "Angry0", "Shift0", "Atk1_0"};
constexpr float kPlaceSide = 2.2f;
constexpr float kPlaceBack = 2.4f;
constexpr float kPlaceStep = 0.07f;
constexpr float kPlaceHeight = 1.5f;
constexpr float kPlaceJump = 12.0f;

struct Table {
    uint32_t index;
    uint32_t size;
};
constexpr Table kPokemon = {1, 0xb6c};
constexpr Table kBreakable[] = {kPokemon, {3, 0x3a4}, {4, 0x598}, {5, 0x88}};

class Call {
public:
    explicit Call(Cpu& c) : m_c(c), m_kept(c) {
        c.r[1] -= kFrame;
        wr32(c.r[1], m_kept.r[1]);
    }
    ~Call() { m_c = m_kept; }
    Call(const Call&) = delete;
    Call& operator=(const Call&) = delete;
    uint32_t frame() const { return m_c.r[1]; }
    uint32_t run(uint32_t function, uint32_t a, uint32_t b = 0, uint32_t c = 0, uint32_t d = 0) {
        m_c.r[3] = a;
        m_c.r[4] = b;
        m_c.r[5] = c;
        m_c.r[6] = d;
        call(m_c, function);
        return m_c.r[3];
    }
    uint32_t method(uint32_t object, uint32_t slot, uint32_t b = 0) { return run(rd32(rd32(object) + slot), object, b); }
    uint32_t manager() const { return rd32(m_kept.r[13] + kObjectManager); }
    uint32_t find(uint32_t number) { return run(kFindObject, manager(), number); }

private:
    Cpu& m_c;
    Cpu m_kept;
};

template <typename Visit> void each_object(Call& guest, const Table& table, Visit visit) {
    uint32_t pool = rd32(guest.run(kObjectTables, 0) + 4 * table.index);
    uint32_t first = rd32(pool + 4);
    uint32_t count = std::min(rd32(pool + 0xc), kMostObjects);
    for (uint32_t i = 0; i < count; i++) {
        uint32_t object = first + i * table.size;
        uint32_t number = rd32(object + kObjectNumber);
        if (number == kNobody || rd32(object) < kFirstTable || rd32(object) >= kPastTable) {
            continue;
        }
        if (visit(object, number)) {
            return;
        }
    }
}

uint32_t first_owner(Call& guest, uint32_t number) {
    for (int step = 0; step < 4; step++) {
        uint32_t object = guest.find(number);
        if (object == 0) {
            return kNobody;
        }
        if (rd16(object + kObjectKind) != kShotKind) {
            return number;
        }
        number = guest.method(object, kOwnerSlot);
    }
    return kNobody;
}

uint32_t hit_object(Call& guest, uint32_t damage) {
    uint32_t found = kNobody;
    for (const Table& table : kBreakable) {
        each_object(guest, table, [&](uint32_t object, uint32_t number) {
            if (guest.method(guest.run(kAccessor, object), kDamageSlot) == damage) {
                found = number;
            }
            return found != kNobody;
        });
        if (found != kNobody) {
            break;
        }
    }
    return found;
}

uint32_t challenge_owner(uint32_t status) {
    uint32_t owner = rd32(status + kStatusOwner);
    uint32_t table = owner >= kFirstPointer && owner < kPastPointers ? rd32(owner) : 0;
    return table >= kFirstChallengeTable && table < kPastChallengeTables ? table : 0;
}

bool g_repeating_hit = false;
bool g_repeating_win = false;

struct Win {
    presence::Event event;
    int left = 0;
};
std::vector<Win> g_wins;

constexpr int kHitPatience = 300;
struct Hit {
    presence::Event event;
    uint32_t damage = 0;
    int left = 0;
};
std::vector<Hit> g_hits;

struct Known {
    std::array<float, 3> position{};
    float heading = 0.0f;
    int still = 0;
};
std::map<uint32_t, Known> g_known;

struct Followed {
    presence::Npc npc;
    std::array<float, 3> speed{};
    int since = 0;
    std::array<float, 3> shown{};
    bool placed = false;
    uint32_t accessor = 0;
    uint16_t motion = 0;
    uint8_t motion_serial = 0;
};
std::map<uint32_t, Followed> g_followed;
NpcLeads g_leads;
uint64_t g_npc_step = 0;

struct Motion {
    uint16_t name = 0;
    uint8_t serial = 0;
};
std::map<uint32_t, Motion> g_motions;
bool g_repeating_motion = false;

uint16_t motion_hash(const std::string& name) {
    uint32_t hash = 0x811c9dc5u;
    for (char letter : name) {
        hash = (hash ^ static_cast<uint8_t>(letter)) * 0x01000193u;
    }
    return static_cast<uint16_t>(hash ^ hash >> 16) | 1;
}

std::map<uint16_t, std::string>& motion_names() {
    static std::map<uint16_t, std::string> names = [] {
        std::map<uint16_t, std::string> known;
        for (const char* name : kMotionNames) {
            known.emplace(motion_hash(name), name);
        }
        return known;
    }();
    return names;
}

void play_motion(Call& guest, uint32_t number, uint16_t motion, uint8_t flags) {
    auto name = motion_names().find(motion);
    if (name == motion_names().end()) {
        return;
    }
    uint32_t text = guest.frame() + kMotionName;
    for (uint32_t i = 0; i <= name->second.size(); i++) {
        wr8(text + i, static_cast<uint8_t>(name->second.c_str()[i]));
    }
    uint32_t handle = guest.frame() + kMotionHandle;
    guest.run(kMakeHandle, handle, guest.manager(), number);
    g_repeating_motion = true;
    guest.run(kPlayMotion, handle, text, flags & kMotionFlags & ~kMotionKeepsCurrent);
    g_repeating_motion = false;
    guest.run(kFreeHandle, handle, kNobody);
}

uint32_t story(Cpu& c) {
    uint32_t data = save_data(c);
    return data ? rd16(data) : 0;
}

float gap_to(const std::array<float, 3>& a, const std::array<float, 3>& b) {
    return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
}

void hear_npcs(const std::vector<presence::Peer>& peers) {
    for (const presence::Peer& peer : peers) {
        for (const presence::Npc& npc : peer.pose.npcs) {
            auto known = g_followed.find(npc.number);
            bool same = known != g_followed.end() && known->second.npc.packet == npc.packet && g_leads.leader(npc.number) == peer.id;
            if (same || peer.sequence - npc.packet > kNpcFresh) {
                continue;
            }
            g_leads.heard(npc.number, peer.id, npc.term, g_npc_step);
            if (g_leads.leader(npc.number) != peer.id) {
                continue;
            }
            Followed heard = known != g_followed.end() ? known->second : Followed{};
            heard.npc = npc;
            heard.speed = {};
            heard.since = 0;
            if (known != g_followed.end() && known->second.npc.term == npc.term) {
                float seconds = static_cast<float>(npc.sent_ms - known->second.npc.sent_ms) / 1000.0f;
                float speed = seconds > 0.0f ? gap_to(npc.position, known->second.npc.position) / seconds : kNpcFastest;
                for (uint32_t i = 0; i < 3 && speed < kNpcFastest && seconds < kNpcAhead; i++) {
                    heard.speed[i] = (npc.position[i] - known->second.npc.position[i]) / seconds;
                }
            }
            g_followed[npc.number] = heard;
        }
    }
}

bool lead_npc(uint32_t number, const std::array<float, 3>& at, const std::vector<presence::Peer>& peers, bool alone) {
    uint32_t own = online::own_id();
    uint32_t leader = g_leads.leader(number);
    float own_gap = gap_to(hero_position(), at);
    float leader_gap = own_gap;
    bool nearest = true;
    uint64_t rank = 0;
    for (const presence::Peer& peer : peers) {
        float gap = gap_to(peer.position, at);
        nearest = nearest && (own_gap < gap || (own_gap == gap && own < peer.id));
        leader_gap = peer.id == leader ? gap : leader_gap;
        rank += coop_place(peer.id) < coop_place(own) ? 1 : 0;
    }
    return g_leads.decide(number, own, nearest, own_gap, leader_gap, alone ? 0 : kLeadWait * (rank + 1), g_npc_step);
}

void follow_npc(Call& guest, uint32_t accessor, uint32_t posture, uint32_t position, Followed& followed) {
    float ahead = std::min(static_cast<float>(++followed.since) / kStepsPerSecond + kNpcDelay, kNpcAhead);
    std::array<float, 3> gap{};
    for (uint32_t i = 0; i < 3; i++) {
        followed.shown[i] = followed.placed ? followed.shown[i] : rdf32(position + 4 * i);
        gap[i] = followed.npc.position[i] + followed.speed[i] * ahead - followed.shown[i];
    }
    followed.placed = true;
    followed.accessor = accessor;
    if (followed.npc.motion != 0 && (followed.motion != followed.npc.motion || followed.motion_serial != followed.npc.motion_serial)) {
        followed.motion = followed.npc.motion;
        followed.motion_serial = followed.npc.motion_serial;
        play_motion(guest, followed.npc.number, followed.motion, followed.motion_serial);
    }
    float apart = std::hypot(gap[0], gap[1], gap[2]);
    if (!std::isfinite(apart)) {
        followed.placed = false;
        return;
    }
    float share = apart > kNpcFar || apart < kNpcClose ? 1.0f : kNpcCatchUp;
    for (uint32_t i = 0; i < 3; i++) {
        followed.shown[i] += gap[i] * share;
        wrf32(position + 4 * i, followed.shown[i] + (i == 1 ? kNpcLift : 0.0f));
    }
    wrf32(guest.method(posture, kRotationSlot) + 4, followed.npc.heading);
}

void npc_frame(Cpu& c, bool park) {
    static uint32_t zone = 0;
    if (!park || !coop_on() || zone != disc::current_field()) {
        zone = disc::current_field();
        g_known.clear();
        g_followed.clear();
        g_leads.clear();
        online::set_npcs(0, {}, {});
        return;
    }
    g_npc_step++;
    uint32_t chapter = story(c);
    std::vector<presence::Peer> peers = online::peers();
    peers.erase(std::remove_if(peers.begin(), peers.end(), [&](const presence::Peer& peer) { return peer.zone != zone || peer.pose.story != chapter; }), peers.end());
    if (coop_in_scene() || coop_alone()) {
        g_followed.clear();
        online::set_npcs(chapter, {}, {});
        return;
    }
    static bool talked = false;
    bool talking = script_running(c);
    bool starting = talking && !talked;
    talked = talking;
    if (talking) {
        g_followed.clear();
    } else {
        hear_npcs(peers);
    }
    uint32_t talker = 0;
    float talker_gap = kTalkReach;
    std::vector<presence::Npc> moving;
    std::vector<presence::Npc> still;
    Call guest(c);
    each_object(guest, kPokemon, [&](uint32_t object, uint32_t number) {
        if (rd8(object + kObjectState) != kRunning || puppets_number(number)) {
            return false;
        }
        uint32_t accessor = guest.run(kAccessor, object);
        uint32_t posture = guest.method(accessor, kPostureSlot);
        uint32_t position = guest.method(posture, kPositionSlot);
        presence::Npc npc{number, {rdf32(position), rdf32(position + 4), rdf32(position + 8)}, rdf32(guest.method(posture, kRotationSlot) + 4)};
        if (!presence::npc_in_reach(npc)) {
            return false;
        }
        if (float gap = gap_to(hero_position(), npc.position); starting && gap < talker_gap) {
            talker = number;
            talker_gap = gap;
        }
        auto followed = g_followed.find(number);
        if (talking ? g_leads.leader(number) != online::own_id() : !lead_npc(number, npc.position, peers, peers.empty())) {
            if (followed != g_followed.end()) {
                follow_npc(guest, accessor, posture, position, followed->second);
            }
            return false;
        }
        const Motion& motion = g_motions[accessor];
        if (followed != g_followed.end()) {
            if (followed->second.motion != 0 && motion.name != 0) {
                play_motion(guest, number, motion.name, motion.serial);
            }
            g_followed.erase(followed);
        }
        npc.motion = motion.name;
        npc.motion_serial = motion.serial;
        Known& known = g_known[number];
        known.still = gap_to(npc.position, known.position) > kNpcStill || std::fabs(npc.heading - known.heading) > kNpcTurned ? 0 : known.still + 1;
        known.position = npc.position;
        known.heading = npc.heading;
        npc.term = g_leads.term(number);
        (known.still < kNpcSettles ? moving : still).push_back(npc);
        return false;
    });
    if (talker != 0) {
        g_leads.take(talker, online::own_id(), g_npc_step);
    }
    online::set_npcs(chapter, moving, still);
}

void win_frame(Cpu& c) {
    for (auto win = g_wins.begin(); win != g_wins.end();) {
        const presence::Event& event = win->event;
        uint32_t status = event.id;
        bool same = status >= kFirstPointer && status < kPastPointers && rd32(status) == event.a && challenge_owner(status) == event.b;
        uint32_t state = same ? rd32(status + kStatusNow) : kNobody;
        if (state == kChallenging) {
            log::write("online", "another player won, so this challenge is won too");
            Call guest(c);
            g_repeating_win = true;
            guest.method(status, kSetStatusSlot, kWon);
            g_repeating_win = false;
        }
        bool wait = state == kStarting && --win->left > 0;
        win = wait ? win + 1 : g_wins.erase(win);
    }
}

struct Seat {
    size_t rank = 0;
    bool led = false;
    std::array<float, 3> place{};
    float heading = 0.0f;
};

Seat own_seat() {
    Seat seat;
    uint32_t own = coop_place(online::own_id());
    uint32_t first = own;
    for (const presence::Peer& peer : online::peers()) {
        if (peer.zone != disc::current_field() || !coop_talks_with(peer)) {
            continue;
        }
        uint32_t place = coop_place(peer.id);
        seat.rank += place < own ? 1 : 0;
        if (place < first) {
            first = place;
            seat.led = true;
            seat.place = peer.position;
            seat.heading = peer.pose.rotation[1];
        }
    }
    return seat;
}

// The collisions are told first: otherwise the hero slides there and stops at the first wall.
void warp(Call& guest, uint32_t hero, const std::array<float, 3>& place) {
    uint32_t spot = guest.frame() + 0x10;
    for (uint32_t i = 0; i < 3; i++) {
        wrf32(spot + 4 * i, place[i]);
    }
    guest.method(guest.method(hero, kCollisionSlot), kCollisionWarpSlot, spot);
    guest.method(guest.method(hero, kPostureSlot), kWarpSlot, spot);
}

void place_frame(Cpu& c, bool park) {
    static bool placed = false;
    static float share = 0.0f;
    static std::array<float, 3> origin{};
    static std::array<float, 3> last{};
    uint32_t hero = controlled_accessor();
    bool starting = step_running() && step_just_shared();
    if (!park || !coop_on() || !(coop_talking() || starting) || coop_alone() || coop_players_here() < 2 || hero == 0) {
        placed = false;
        return;
    }
    Seat seat = own_seat();
    if (!seat.led) {
        placed = false;
        return;
    }
    Call guest(c);
    uint32_t posture = guest.method(hero, kPostureSlot);
    uint32_t position = guest.method(posture, kPositionSlot);
    uint32_t rotation = guest.method(posture, kRotationSlot);
    std::array<float, 3> now = {rdf32(position), rdf32(position + 4), rdf32(position + 8)};
    // Each game moves its own hero in a scene: it stays there until the first player has come too.
    bool moved = !placed || std::hypot(now[0] - last[0], now[2] - last[2]) > kPlaceJump;
    if (moved && std::hypot(now[0] - seat.place[0], now[2] - seat.place[2]) > kPlaceJump) {
        placed = false;
        return;
    }
    if (!placed) {
        placed = true;
        share = 0.0f;
        origin = now;
    }
    share = std::min(1.0f, share + kPlaceStep);
    float side = seat.rank == 1 ? kPlaceSide : seat.rank == 2 ? -kPlaceSide : 0.0f;
    float back = seat.rank >= 3 ? 2.0f * kPlaceSide : kPlaceBack;
    float ahead_x = std::sin(seat.heading / 57.29578f);
    float ahead_z = std::cos(seat.heading / 57.29578f);
    std::array<float, 2> goal = {seat.place[0] - ahead_z * side - ahead_x * back, seat.place[2] + ahead_x * side - ahead_z * back};
    if (std::hypot(goal[0] - origin[0], goal[1] - origin[2]) > kPlaceJump) {
        share = 1.0f;
    }
    std::array<float, 3> spot = {origin[0] + (goal[0] - origin[0]) * share, now[1], origin[2] + (goal[1] - origin[2]) * share};
    if (std::fabs(now[1] - seat.place[1]) > kPlaceHeight) {
        spot[1] = seat.place[1];
    }
    if (std::hypot(spot[0] - now[0], spot[1] - now[1], spot[2] - now[2]) > kPlaceJump) {
        warp(guest, hero, spot);
    } else {
        for (uint32_t i = 0; i < 3; i++) {
            wrf32(position + 4 * i, spot[i]);
        }
    }
    wrf32(rotation + 4, seat.heading);
    last = spot;
    show_player_at(spot);
}

}

void join_step_at(Cpu& c, const std::array<float, 3>& place) {
    std::array<float, 3> now = hero_position();
    uint32_t hero = controlled_accessor();
    if (hero == 0 || place == std::array<float, 3>{} || std::hypot(now[0] - place[0], now[1] - place[1], now[2] - place[2]) <= kPlaceJump) {
        return;
    }
    Call guest(c);
    warp(guest, hero, place);
    show_player_at(place);
}

uint32_t coop_place(uint32_t id) {
    std::vector<uint32_t> order;
    uint32_t host = online::own_id();
    for (const presence::Peer& peer : online::peers()) {
        order.push_back(peer.id);
        host = peer.hosting ? peer.id : host;
    }
    order.push_back(online::own_id());
    std::sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return (a == host) != (b == host) ? a == host : a < b; });
    return static_cast<uint32_t>(std::find(order.begin(), order.end(), id) - order.begin());
}

bool pokemon_motion(uint32_t accessor, const std::string& name, uint32_t flags) {
    if (g_repeating_motion || !online::running()) {
        return false;
    }
    uint16_t hash = motion_hash(name);
    motion_names().try_emplace(hash, name);
    Motion& motion = g_motions[accessor];
    if (motion.name != hash || (flags & kMotionKeepsCurrent) == 0) {
        motion.name = hash;
        motion.serial = static_cast<uint8_t>(((motion.serial & ~kMotionFlags) + kMotionStep) | (flags & kMotionFlags));
    }
    return std::any_of(g_followed.begin(), g_followed.end(), [&](const auto& entry) { return entry.second.accessor == accessor && entry.second.motion != 0; });
}

bool hits_pokemon(Cpu& c) {
    if (c.lr < kHitCode || c.lr >= kHitCodeEnd) {
        return false;
    }
    uint32_t accessor = c.r[31];
    Call guest(c);
    return guest.run(kNumberOf, accessor) >> 28 == kPokemon.index;
}

void accept_lesson_attack(Cpu& c) {
    if ((c.r[5] & kOtherHeroAttacks) == 0 || story(c) != kAttackLesson) {
        return;
    }
    uint32_t damage = c.r[3];
    bool teacher = false;
    {
        Call guest(c);
        teacher = hit_object(guest, damage) == kAttackTeacher;
    }
    if (teacher) {
        c.r[5] = kThunder;
        wr32(c.r[1] + kHitFlags, (rd32(c.r[1] + kHitFlags) & ~kAttackFlags) | kThunderFlags);
    }
}

void hit_taken(Cpu& c, HleFunction original) {
    accept_lesson_attack(c);
    uint32_t hero = controlled_accessor();
    if (g_repeating_hit || !coop_on() || coop_alone() || hero == 0 || coop_players_here() < 2) {
        original(c);
        return;
    }
    uint32_t owner = kNobody;
    uint32_t own = kNobody;
    uint32_t target = kNobody;
    presence::Event event;
    {
        uint32_t damage = c.r[3];
        uint32_t attacker = c.r[4];
        event.kind = kSharedHit;
        event.a = c.r[5];
        event.b = c.r[9];
        event.c = c.r[10];
        event.f1 = static_cast<float>(c.f[1]);
        event.d = rd32(c.r[1] + kHitFlags);
        for (uint32_t i = 0; i < 3; i++) {
            event.vector[i] = rdf32(c.r[6] + 4 * i);
            event.offset[i] = rdf32(c.r[7] + 4 * i);
        }
        Call guest(c);
        own = guest.run(kNumberOf, hero);
        owner = first_owner(guest, attacker);
        if (owner == own) {
            target = hit_object(guest, damage);
        }
    }
    if (puppets_number(owner)) {
        return;
    }
    if (target != kNobody && !puppets_number(target)) {
        event.id = target;
        record(event);
        if (target >> 28 == kPokemon.index) {
            g_leads.take(target, online::own_id(), g_npc_step);
        }
        log::write("online", "hit %08x: attack %08x, strength %g, flags %x", target, event.a, event.f1, event.d);
    }
    original(c);
}

void apply_shared_hit(Cpu& c, const presence::Event& event) {
    bool breakable = std::any_of(std::begin(kBreakable), std::end(kBreakable), [&](const Table& table) { return table.index == event.id >> 28; });
    if (controlled_accessor() == 0 || !breakable || puppets_number(event.id)) {
        return;
    }
    Call guest(c);
    uint32_t object = guest.find(event.id);
    if (object == 0 || rd8(object + kObjectState) != kRunning) {
        log::write("online", "a player hit %08x, which is not here", event.id);
        return;
    }
    log::write("online", "a hit on %08x arrives", event.id);
    g_hits.push_back({event, guest.method(guest.run(kAccessor, object), kDamageSlot), kHitPatience});
}

bool hits_waiting() {
    return !g_hits.empty();
}

void hit_step(Cpu& c, HleFunction original) {
    uint32_t damage = c.r[3];
    uint32_t hero = g_hits.empty() || script_running(c) ? 0 : controlled_accessor();
    auto hit = std::find_if(g_hits.begin(), g_hits.end(), [&](const Hit& entry) { return entry.damage == damage; });
    if (hero != 0 && hit != g_hits.end()) {
        presence::Event event = hit->event;
        g_hits.erase(hit);
        Call guest(c);
        uint32_t own = guest.run(kNumberOf, hero);
        uint32_t effect = puppets_effect_loaded(c, event.b) ? event.b : kNobody;
        uint32_t frame = c.r[1];
        wr32(frame + 0x8, kNobody);
        wr32(frame + 0xc, event.d);
        for (uint32_t i = 0; i < 3; i++) {
            wrf32(frame + 0x40 + 4 * i, event.vector[i]);
            wrf32(frame + 0x50 + 4 * i, event.offset[i]);
        }
        c.r[5] = event.a;
        c.r[6] = frame + 0x40;
        c.r[7] = frame + 0x50;
        c.r[8] = 0;
        c.r[9] = effect;
        c.r[10] = event.c;
        c.f[1] = event.f1;
        g_repeating_hit = true;
        guest.run(kHitTaken, damage, own);
        g_repeating_hit = false;
        log::write("online", "a player hit %08x: attack %08x, strength %g", event.id, event.a, event.f1);
    }
    original(c);
}

void challenge_status(Cpu& c, HleFunction original) {
    uint32_t status = c.r[3];
    if (c.r[4] == kWon && rd32(status + kStatusNow) == kChallenging && !g_repeating_win && coop_on() && !coop_alone() && coop_players_here() > 1 && challenge_owner(status) != 0) {
        presence::Event event;
        event.kind = kSharedWin;
        event.id = status;
        event.a = rd32(status);
        event.b = challenge_owner(status);
        record(event);
        log::write("online", "won a challenge, telling the others");
    }
    original(c);
}

void apply_shared_win(const presence::Event& event) {
    g_wins.push_back({event, kWinPatience});
}

void coop_world_frame(Cpu& c, bool park) {
    if (!park) {
        g_wins.clear();
        g_hits.clear();
    }
    if (!script_running(c)) {
        g_hits.erase(std::remove_if(g_hits.begin(), g_hits.end(), [](Hit& hit) {
            if (--hit.left == 0) {
                log::write("online", "a player hit %08x, which never read it", hit.event.id);
            }
            return hit.left <= 0;
        }), g_hits.end());
    }
    win_frame(c);
    npc_frame(c, park);
    place_frame(c, park);
}

}
