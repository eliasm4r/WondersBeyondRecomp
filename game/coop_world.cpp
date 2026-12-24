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
#include <vector>

#include "wp/disc.h"
#include "wp/log.h"
#include "wp/memory.h"
#include "wp/online.h"

namespace wp::game {

namespace {

constexpr uint32_t kObjectTables = 0x80076750;
constexpr uint32_t kAccessor = 0x800c5af0;
constexpr uint32_t kNumberOf = 0x800b4150;
constexpr uint32_t kFindObject = 0x800d4c30;
constexpr uint32_t kObjectManager = 0xffffc9d0;
constexpr uint32_t kHitTaken = 0x8009c810;
constexpr uint32_t kOwnerSlot = 0x20;
constexpr uint32_t kDamageSlot = 0x6c;
constexpr uint32_t kPostureSlot = 0x40;
constexpr uint32_t kPositionSlot = 0x54;
constexpr uint32_t kRotationSlot = 0x60;
constexpr uint32_t kObjectNumber = 0x4;
constexpr uint32_t kObjectKind = 0x8;
constexpr uint32_t kObjectState = 0x18;
constexpr uint32_t kRunning = 4;
constexpr uint32_t kShotKind = 7;
constexpr uint32_t kNobody = 0xffffffffu;
constexpr uint32_t kFrame = 0x100;
constexpr uint32_t kMostObjects = 400;
constexpr uint32_t kFirstTable = 0x80400000;
constexpr uint32_t kPastTable = 0x80480000;
constexpr uint32_t kFirstPointer = 0x80000000;
constexpr uint32_t kPastPointers = 0x81800000;
constexpr uint32_t kSetStatusSlot = 0x54;
constexpr uint32_t kStatusNow = 0x8;
constexpr uint32_t kStatusOwner = 0x20;
constexpr uint32_t kFirstChallengeTable = 0x80436000;
constexpr uint32_t kPastChallengeTables = 0x80440000;
constexpr uint32_t kStarting = 0;
constexpr uint32_t kChallenging = 1;
constexpr uint32_t kWon = 2;
constexpr int kWinPatience = 600;
constexpr uint32_t kHitCode = 0x8009d030;
constexpr uint32_t kHitCodeEnd = 0x8009d100;
constexpr uint16_t kAttackLesson = 590;
constexpr uint32_t kAttackTeacher = 0x10050000;
constexpr uint32_t kHitFlags = 0xc;
constexpr uint32_t kThunder = 0x8;
constexpr uint32_t kThunderFlags = 0x20;
constexpr uint32_t kAttackFlags = 0xff;
constexpr uint32_t kOtherHeroAttacks = 0x2 | 0x4 | 0x10;
constexpr float kNpcStill = 0.02f;
constexpr int kNpcRepeat = 60;
constexpr int kNpcFresh = 30;
constexpr float kNpcClose = 0.15f;
constexpr float kNpcFar = 12.0f;
constexpr float kNpcCatchUp = 0.25f;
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
    uint32_t run(uint32_t function, uint32_t a, uint32_t b = 0) {
        m_c.r[3] = a;
        m_c.r[4] = b;
        call(m_c, function);
        return m_c.r[3];
    }
    uint32_t method(uint32_t object, uint32_t slot, uint32_t b = 0) { return run(rd32(rd32(object) + slot), object, b); }
    uint32_t find(uint32_t number) { return run(kFindObject, rd32(m_kept.r[13] + kObjectManager), number); }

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
    uint32_t number = 0;
    std::array<float, 3> position{};
    int since = 0;
};
std::vector<Known> g_sent;
size_t g_next_npc = 0;

struct Followed {
    presence::Npc npc;
    int since = 0;
};
std::vector<Followed> g_followed;

uint32_t story(Cpu& c) {
    uint32_t data = save_data(c);
    return data ? rd16(data) : 0;
}

void send_npcs(Cpu& c, uint32_t chapter) {
    std::vector<presence::Npc> moving;
    {
        Call guest(c);
        each_object(guest, kPokemon, [&](uint32_t object, uint32_t number) {
            if (rd8(object + kObjectState) != kRunning || puppets_number(number)) {
                return false;
            }
            uint32_t posture = guest.method(guest.run(kAccessor, object), kPostureSlot);
            uint32_t position = guest.method(posture, kPositionSlot);
            std::array<float, 3> at = {rdf32(position), rdf32(position + 4), rdf32(position + 8)};
            float heading = rdf32(guest.method(posture, kRotationSlot) + 4);
            auto known = std::find_if(g_sent.begin(), g_sent.end(), [&](const Known& entry) { return entry.number == number; });
            if (known == g_sent.end()) {
                g_sent.push_back({number, {}, kNpcRepeat});
                known = g_sent.end() - 1;
            }
            float moved = std::hypot(at[0] - known->position[0], at[1] - known->position[1], at[2] - known->position[2]);
            if (++known->since >= kNpcRepeat || moved > kNpcStill) {
                moving.push_back({number, at, heading});
            }
            return false;
        });
    }
    std::vector<presence::Npc> chosen;
    for (size_t i = 0; i < std::min(moving.size(), presence::kMostNpcs); i++) {
        const presence::Npc& npc = moving[(g_next_npc + i) % moving.size()];
        auto known = std::find_if(g_sent.begin(), g_sent.end(), [&](const Known& entry) { return entry.number == npc.number; });
        known->position = npc.position;
        known->since = 0;
        chosen.push_back(npc);
    }
    g_next_npc = moving.empty() ? 0 : (g_next_npc + chosen.size()) % moving.size();
    online::set_npcs(chapter, chosen);
}

uint32_t nearest_player(const std::vector<presence::Peer>& peers, const std::array<float, 3>& place) {
    auto apart = [&](const std::array<float, 3>& at) { return std::hypot(at[0] - place[0], at[1] - place[1], at[2] - place[2]); };
    uint32_t nearest = online::own_id();
    float least = apart(hero_position());
    for (const presence::Peer& peer : peers) {
        float gap = apart(peer.position);
        if (gap < least || (gap == least && peer.id < nearest)) {
            least = gap;
            nearest = peer.id;
        }
    }
    return nearest;
}

void follow_npcs(Cpu& c, const std::vector<presence::Peer>& peers) {
    for (const presence::Peer& peer : peers) {
        for (const presence::Npc& npc : peer.pose.npcs) {
            if (nearest_player(peers, npc.position) != peer.id) {
                continue;
            }
            auto known = std::find_if(g_followed.begin(), g_followed.end(), [&](const Followed& entry) { return entry.npc.number == npc.number; });
            if (known == g_followed.end()) {
                g_followed.push_back({npc, 0});
            } else if (known->npc.position != npc.position || known->npc.heading != npc.heading || known->since > 2) {
                *known = {npc, 0};
            }
        }
    }
    g_followed.erase(std::remove_if(g_followed.begin(), g_followed.end(), [&](const Followed& entry) { return nearest_player(peers, entry.npc.position) == online::own_id(); }), g_followed.end());
    Call guest(c);
    for (Followed& followed : g_followed) {
        if (++followed.since > kNpcFresh + kNpcRepeat) {
            continue;
        }
        uint32_t object = guest.find(followed.npc.number);
        if (object == 0 || rd8(object + kObjectState) != kRunning || puppets_number(followed.npc.number)) {
            continue;
        }
        uint32_t posture = guest.method(guest.run(kAccessor, object), kPostureSlot);
        uint32_t position = guest.method(posture, kPositionSlot);
        std::array<float, 3> gap{};
        for (uint32_t i = 0; i < 3; i++) {
            gap[i] = followed.npc.position[i] - rdf32(position + 4 * i);
        }
        float apart = std::hypot(gap[0], gap[1], gap[2]);
        if (!std::isfinite(apart) || apart < kNpcClose) {
            continue;
        }
        float share = apart > kNpcFar ? 1.0f : kNpcCatchUp;
        for (uint32_t i = 0; i < 3; i++) {
            wrf32(position + 4 * i, rdf32(position + 4 * i) + gap[i] * share);
        }
        wrf32(guest.method(posture, kRotationSlot) + 4, followed.npc.heading);
    }
}

void npc_frame(Cpu& c, bool park) {
    static uint32_t zone = 0;
    if (!park || !coop_on() || coop_players_here() < 2 || zone != disc::current_field()) {
        zone = disc::current_field();
        g_sent.clear();
        g_followed.clear();
        online::set_npcs(0, {});
        return;
    }
    uint32_t chapter = story(c);
    std::vector<presence::Peer> peers = online::peers();
    peers.erase(std::remove_if(peers.begin(), peers.end(), [&](const presence::Peer& peer) { return peer.zone != zone || peer.pose.story != chapter; }), peers.end());
    send_npcs(c, chapter);
    if (!peers.empty() && !coop_in_scene() && !coop_alone() && !script_running(c)) {
        follow_npcs(c, peers);
    } else {
        g_followed.clear();
    }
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

void place_frame(Cpu& c, bool park) {
    static bool placed = false;
    static float share = 0.0f;
    static std::array<float, 3> origin{};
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
    for (uint32_t i = 0; i < 3; i++) {
        wrf32(position + 4 * i, spot[i]);
    }
    wrf32(rotation + 4, seat.heading);
    show_player_at(spot);
}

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
