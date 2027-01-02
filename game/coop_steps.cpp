#include "addresses.h"
#include "coop_steps.h"
#include "attractions.h"
#include "coop.h"
#include "coop_rules.h"
#include "coop_world.h"
#include "modifiers.h"
#include "puppets.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "wp/disc.h"
#include "wp/log.h"
#include "wp/memory.h"
#include "wp/online.h"

namespace wp::game {

namespace {

using namespace address;

constexpr uint32_t kManager = 0xffffc9f0;
constexpr uint32_t kFirstList = 0x18;
constexpr uint32_t kRunningCount = 0x248;
constexpr uint32_t kEntryBytes = 0x30;
constexpr uint32_t kEntryTarget = 0x4;
constexpr uint32_t kEntryRanged = 0x8;
constexpr uint32_t kEntryFirst = 0xc;
constexpr uint32_t kEntryLast = 0x10;
constexpr uint32_t kListKinds = 10;
constexpr uint32_t kMostEntries = 256;
constexpr uint32_t kFrame = 0x100;
constexpr uint32_t kTogether = 1;
constexpr float kNear = 25.0f;
constexpr int kPatience = 600;
constexpr int kHitsFirst = 300;
constexpr int kSameStart = 45;
constexpr int kSharedSteps = 180;
constexpr int kAskAgain = 10;
constexpr int kStepSettles = 5;
constexpr uint32_t kAnyEntry = 0xffffffffu;

struct Pending {
    presence::Event event;
    uint32_t zone = 0;
    int left = 0;
};
std::vector<Pending> g_pending;
uint32_t g_last_step = 0;
int g_since_shared = kSharedSteps;
bool g_running = false;
struct Asked {
    bool on = false;
    uint32_t zone = 0;
    uint32_t list = 0;
    uint32_t target = 0;
    std::array<float, 3> place{};
    bool placed = false;
    bool here = false;
    int age = 0;
};
Asked g_asked;
bool g_repeating = false;
bool g_on_arrival = false;

std::string text_at(uint32_t address) {
    std::string text;
    for (uint32_t i = 0; address >= 0x80000000u && i < 48 && rd8(address + i) != 0; i++) {
        text.push_back(static_cast<char>(rd8(address + i)));
    }
    return text;
}

uint32_t entry_of(uint32_t manager, uint32_t list, uint32_t index) {
    uint32_t entries = list < kListKinds ? rd32(manager + kFirstList + 4 * list) : 0;
    for (uint32_t i = 0; entries != 0 && i <= std::min(index, kMostEntries); i++) {
        if (rd32(entries + i * kEntryBytes) == 0) {
            return 0;
        }
    }
    return entries != 0 && index <= kMostEntries ? entries + index * kEntryBytes : 0;
}

uint32_t hash_of(const std::string& text) {
    uint32_t hash = 2166136261u;
    for (unsigned char letter : text) {
        hash = (hash ^ letter) * 16777619u;
    }
    return hash;
}

bool near(const std::array<float, 3>& at, const std::array<float, 3>& place) {
    return std::hypot(at[0] - place[0], at[1] - place[1], at[2] - place[2]) <= kNear;
}

std::vector<uint32_t> far_players(const std::array<float, 3>& place) {
    std::vector<uint32_t> away;
    for (const presence::Peer& peer : online::peers()) {
        if (peer.zone != 0 && peer.zone == disc::current_field() && !near(peer.position, place)) {
            away.push_back(peer.id);
        }
    }
    return away;
}

void stop_asking() {
    if (g_asked.on) {
        g_asked.on = false;
        clear_waiting();
    }
}

void note_started(uint32_t hash) {
    g_last_step = hash;
    g_since_shared = 0;
    g_running = true;
    stop_asking();
    coop_step_talk(hash);
}

void share(uint32_t list, uint32_t index, uint32_t target, uint32_t hash) {
    presence::Event event;
    event.kind = kSharedStep;
    event.id = hash;
    event.a = list;
    event.b = index;
    event.c = target;
    event.offset = hero_position();
    record(event);
    note_started(hash);
}

bool in_chapter(Cpu& c, uint32_t entry) {
    uint32_t data = save_data(c);
    uint32_t chapter = data != 0 ? rd16(data) : 0;
    return rd32(entry + kEntryRanged) == 0 || (chapter >= rd32(entry + kEntryFirst) && chapter <= rd32(entry + kEntryLast));
}

bool dispatch(Cpu& c, uint32_t manager, uint32_t list, uint32_t target, uint32_t index) {
    Cpu kept = c;
    c.r[1] -= kFrame;
    wr32(c.r[1], kept.r[1]);
    c.r[3] = manager;
    c.r[4] = list;
    c.r[5] = target;
    c.r[6] = 1;
    c.r[7] = 1;
    c.r[8] = 0;
    c.r[9] = index;
    call(c, kDispatch);
    bool started = c.r[3] != 0;
    c = kept;
    return started;
}

void ask_again(Cpu& c, uint32_t manager) {
    if (!g_asked.on) {
        return;
    }
    if (!g_asked.placed) {
        g_asked.placed = true;
        g_asked.place = hero_position();
    }
    bool here = near(hero_position(), g_asked.place);
    std::vector<uint32_t> away = far_players(g_asked.place);
    if (here != g_asked.here && !here) {
        clear_waiting();
    }
    g_asked.here = here;
    if (here && !away.empty()) {
        show_waiting(away);
    }
    if (!here || !away.empty()) {
        g_asked.age = 0;
    } else if (rd32(manager + kRunningCount) == 0 && g_asked.age++ % kAskAgain == 0) {
        Asked asked = g_asked;
        if (dispatch(c, manager, asked.list, asked.target, kAnyEntry) || asked.age > kPatience) {
            stop_asking();
        }
    }
}

bool start_pending(Cpu& c, uint32_t manager, const presence::Event& event) {
    uint32_t entry = entry_of(manager, event.a, event.b);
    std::string name = entry != 0 ? text_at(rd32(entry)) : std::string();
    if (hash_of(name) != event.id || !shared_step(event.a, name)) {
        log::write("online", "a player started step %u/%u, which is not here", event.a, event.b);
        return true;
    }
    g_repeating = true;
    bool started = dispatch(c, manager, event.a, rd32(entry + kEntryTarget), event.b);
    g_repeating = false;
    if (started) {
        g_on_arrival = false;
        note_started(event.id);
        join_step_at(c, event.offset);
        log::write("online", "step %s starts with the other players", name.c_str());
    }
    return started;
}

}

bool step_running() {
    return g_running;
}

bool step_on_arrival() {
    return g_on_arrival;
}

bool step_waiting() {
    return !g_pending.empty();
}

bool script_running(Cpu& c) {
    uint32_t manager = rd32(c.r[13] + kManager);
    return manager >= 0x80000000u && rd32(manager + kRunningCount) != 0;
}

bool step_just_shared() {
    return g_since_shared < kSharedSteps;
}

void step_start(Cpu& c, HleFunction original) {
    uint32_t manager = c.r[3];
    uint32_t list = c.r[4];
    uint32_t index = c.r[5];
    uint32_t entry = coop_on() && !coop_alone() && !g_repeating && coop_players_here() > 1 ? entry_of(manager, list, index) : 0;
    std::string name = entry != 0 ? text_at(rd32(entry)) : std::string();
    if (!shared_step(list, name)) {
        original(c);
        g_on_arrival = c.r[3] != 0 ? step_of_arrival(list) : g_on_arrival;
        return;
    }
    uint32_t hash = hash_of(name);
    bool repeated = std::any_of(g_pending.begin(), g_pending.end(), [&](const Pending& pending) { return pending.event.id == hash; });
    if (repeated) {
        c.r[3] = 0;
        return;
    }
    if (list == kTogether) {
        std::array<float, 3> here = hero_position();
        if (!far_players(here).empty() && !(g_asked.on && far_players(g_asked.place).empty())) {
            uint32_t target = rd32(entry + kEntryTarget);
            if (!g_asked.on || g_asked.target != target) {
                log::write("online", "step %s waits for the other players", name.c_str());
                g_asked = {true, disc::current_field(), list, target};
            }
            c.r[3] = 0;
            return;
        }
    }
    uint32_t target = rd32(entry + kEntryTarget);
    original(c);
    if (c.r[3] != 0) {
        g_on_arrival = false;
        share(list, index, target, hash);
        log::write("online", "step %s starts for everyone", name.c_str());
    }
}

void apply_shared_step(const presence::Event& event) {
    bool waiting = std::any_of(g_pending.begin(), g_pending.end(), [&](const Pending& pending) { return pending.event.id == event.id; });
    if (waiting || (event.id == g_last_step && (g_running || g_since_shared < kSameStart))) {
        return;
    }
    g_pending.push_back({event, disc::current_field(), kPatience});
}

void coop_steps_frame(Cpu& c, bool park) {
    g_since_shared = std::min(g_since_shared + 1, kSharedSteps);
    if (!coop_on() || disc::current_field() == 0) {
        g_pending.clear();
        g_running = false;
        stop_asking();
        return;
    }
    find_portraits();
    if (disc::current_field() != g_asked.zone) {
        stop_asking();
    }
    g_pending.erase(std::remove_if(g_pending.begin(), g_pending.end(), [](const Pending& pending) { return pending.zone != disc::current_field(); }), g_pending.end());
    if (g_running && scene_changing()) {
        g_running = false;
        log::write("online", "the shared step ends with its zone");
    }
    uint32_t manager = rd32(c.r[13] + kManager);
    if (!park || manager < 0x80000000u) {
        return;
    }
    if (g_running && rd32(manager + kRunningCount) == 0 && g_since_shared > kStepSettles) {
        g_running = false;
        log::write("online", "the shared step is over");
    }
    ask_again(c, manager);
    if (coop_alone()) {
        g_pending.erase(std::remove_if(g_pending.begin(), g_pending.end(), [&](const Pending& pending) {
            uint32_t entry = entry_of(manager, pending.event.a, pending.event.b);
            return entry == 0 || text_at(rd32(entry)).compare(0, 2, "Tk") == 0;
        }), g_pending.end());
    }
    for (auto pending = g_pending.begin(); pending != g_pending.end();) {
        bool busy = rd32(manager + kRunningCount) != 0 || coop_alone();
        if (busy) {
            break;
        }
        uint32_t entry = entry_of(manager, pending->event.a, pending->event.b);
        bool hits = hits_waiting() && pending->left > kPatience - kHitsFirst;
        bool done = !hits && (entry == 0 || in_chapter(c, entry)) && start_pending(c, manager, pending->event);
        if (!done && --pending->left < 0) {
            log::write("online", "step %u/%u of another player never started here", pending->event.a, pending->event.b);
            done = true;
        }
        pending = done ? g_pending.erase(pending) : pending + 1;
    }
}

}
