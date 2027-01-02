#include "coop.h"
#include "attractions.h"
#include "achievement_rules.h"
#include "coop_rules.h"
#include "coop_steps.h"
#include "coop_world.h"
#include "modifiers.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>

#include "wp/disc.h"
#include "wp/log.h"
#include "wp/memory.h"
#include "wp/online.h"

namespace wp::game {

namespace {

constexpr uint32_t kShareEveryFrames = 300;

uint32_t g_frames = 0;
uint16_t g_lead_seen = 0;
bool g_met_host = false;
std::vector<std::pair<uint32_t, uint32_t>> g_hits_heard;
struct Challenger {
    uint32_t id = 0;
    std::vector<uint8_t> baseline;
};
std::vector<Challenger> g_challengers;

void apply_hits(Cpu& c) {
    std::vector<std::pair<uint32_t, uint32_t>> heard;
    for (const presence::Peer& peer : online::peers()) {
        auto known = std::find_if(g_hits_heard.begin(), g_hits_heard.end(), [&](const auto& entry) { return entry.first == peer.id; });
        uint32_t last = known != g_hits_heard.end() ? known->second : 0;
        uint32_t newest = last;
        for (const presence::Event& event : peer.pose.events) {
            if (static_cast<int32_t>(event.serial - newest) > 0) {
                newest = event.serial;
            }
            if (known != g_hits_heard.end() && (event.kind == kSharedHit || event.kind == kSharedWin || event.kind == kSharedStep) && peer.zone != 0 && peer.zone == disc::current_field() && static_cast<int32_t>(event.serial - last) > 0) {
                if (event.kind == kSharedHit) {
                    apply_shared_hit(c, event);
                } else if (event.kind == kSharedStep) {
                    apply_shared_step(event);
                } else {
                    apply_shared_win(event);
                }
            }
            if (known != g_hits_heard.end() && event.kind == kAttractionResult && static_cast<int32_t>(event.serial - last) > 0) {
                attraction_result(peer.name, event.a, event.b);
            }
        }
        heard.push_back({peer.id, newest});
    }
    g_hits_heard.swap(heard);
}
std::vector<std::pair<uint32_t, std::vector<uint8_t>>> g_received;

std::vector<uint8_t> read_save(uint32_t data) {
    std::vector<uint8_t> save(kSaveDataSize);
    for (size_t i = 0; i < save.size(); i++) {
        save[i] = rd8(data + static_cast<uint32_t>(i));
    }
    return save;
}

}

void coop_frame(Cpu& c, bool share) {
    if (!coop_on()) {
        g_received.clear();
        g_hits_heard.clear();
        g_frames = 0;
        g_lead_seen = 0;
        g_met_host = false;
        return;
    }
    apply_hits(c);
    for (auto& [id, save] : online::take_progress()) {
        if (save.size() < kSaveDataSize) {
            continue;
        }
        save.resize(kSaveDataSize);
        if (!plausible_save(save.data())) {
            log::write("online", "story progress with an impossible chapter %u is ignored", save_chapter(save.data()));
            continue;
        }
        auto kept = std::find_if(g_received.begin(), g_received.end(), [&](const auto& entry) { return entry.first == id; });
        if (kept == g_received.end() || save_chapter(kept->second.data()) != save_chapter(save.data())) {
            log::write("online", "story progress received from a player (chapter %u)", save_chapter(save.data()));
        }
        bool known = false;
        for (auto& entry : g_received) {
            if (entry.first == id) {
                entry.second = std::move(save);
                known = true;
                break;
            }
        }
        if (!known) {
            g_received.push_back({id, std::move(save)});
        }
    }
    if (!share || g_frames++ % kShareEveryFrames != 0) {
        return;
    }
    if (uint32_t data = save_data(c)) {
        std::vector<uint8_t> save = read_save(data);
        static double fake_after = -1;
        static unsigned fake_chapter = 0;
        static const bool fake = std::getenv("WP_FAKE_LEAD") && std::sscanf(std::getenv("WP_FAKE_LEAD"), "%lf,%u", &fake_after, &fake_chapter) == 2;
        static const auto started = std::chrono::steady_clock::now();
        if (fake && std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count() >= fake_after) {
            save[0] = static_cast<uint8_t>(fake_chapter >> 8);
            save[1] = static_cast<uint8_t>(fake_chapter);
        }
        online::set_progress(save);
    }
}

std::vector<uint32_t> coop_players_past(Cpu& c, bool challenge) {
    std::vector<uint32_t> past;
    uint32_t data = save_data(c);
    if (!data) {
        return past;
    }
    std::vector<uint8_t> mine = challenge ? read_save(data) : std::vector<uint8_t>();
    for (const presence::Peer& peer : online::peers()) {
        auto received = std::find_if(g_received.begin(), g_received.end(), [&](const auto& entry) { return entry.first == peer.id; });
        if (peer.pose.story > rd16(data) || (challenge && received != g_received.end() && won_beyond(mine.data(), received->second.data()))) {
            past.push_back(peer.id);
        }
    }
    return past;
}

int coop_players_here() {
    if (!coop_on()) {
        return 1;
    }
    uint32_t zone = disc::current_field();
    int players = 1;
    for (const presence::Peer& peer : online::peers()) {
        players += zone != 0 && peer.zone == zone;
    }
    return players;
}

bool coop_challenge_won(Cpu& c, bool challenging) {
    if (!challenging || !coop_on()) {
        g_challengers.clear();
        return false;
    }
    uint32_t zone = disc::current_field();
    for (const presence::Peer& peer : online::peers()) {
        bool known = std::any_of(g_challengers.begin(), g_challengers.end(), [&](const Challenger& entry) { return entry.id == peer.id; });
        if (zone != 0 && peer.zone == zone && peer.pose.waiting == presence::kWaitingChallenge && !known) {
            g_challengers.push_back({peer.id, {}});
        }
    }
    uint32_t data = save_data(c);
    if (!data || g_challengers.empty()) {
        return false;
    }
    std::vector<uint8_t> mine;
    for (Challenger& challenger : g_challengers) {
        auto received = std::find_if(g_received.begin(), g_received.end(), [&](const auto& entry) { return entry.first == challenger.id; });
        if (received == g_received.end()) {
            continue;
        }
        if (challenger.baseline.empty()) {
            challenger.baseline = received->second;
            continue;
        }
        if (!won_beyond(challenger.baseline.data(), received->second.data())) {
            continue;
        }
        if (mine.empty()) {
            mine = read_save(data);
        }
        if (won_beyond(mine.data(), received->second.data())) {
            g_challengers.clear();
            return true;
        }
    }
    return false;
}

void coop_look_for_host() {
    g_met_host = false;
}

uint32_t coop_zone_to_join(Cpu& c, Arrival& arrival) {
    for (const presence::Peer& peer : online::peers()) {
        g_met_host |= peer.hosting && peer.zone != 0 && peer.zone == disc::current_field();
    }
    uint32_t data = save_data(c);
    if (!data || g_received.empty() || !coop_on()) {
        return 0;
    }
    uint16_t mine = rd16(data);
    uint16_t best = mine;
    uint32_t zone = 0;
    for (const presence::Peer& peer : online::peers()) {
        for (const auto& entry : g_received) {
            uint16_t chapter = save_chapter(entry.second.data());
            if (entry.first == peer.id && peer.zone != 0 && (chapter > best || (chapter == best && peer.hosting && zone == 0 && !g_met_host))) {
                best = chapter;
                zone = peer.zone;
                arrival = arrival_in(entry.second.data(), zone);
            }
        }
    }
    if (best > mine) {
        bool seen = g_lead_seen == best;
        g_lead_seen = best;
        return seen ? zone : 0;
    }
    g_lead_seen = 0;
    return zone != disc::current_field() ? zone : 0;
}

void coop_before_field_load(Cpu& c) {
    uint32_t data = save_data(c);
    if (!data || g_received.empty() || !coop_on()) {
        return;
    }
    std::vector<uint8_t> mine = read_save(data);
    uint16_t chapter = save_chapter(mine.data());
    bool changed = false;
    for (const auto& entry : g_received) {
        changed |= merge_progress(mine.data(), entry.second.data());
    }
    g_received.clear();
    if (!changed) {
        return;
    }
    size_t written = 0;
    for (size_t i = 0; i < mine.size(); i++) {
        if (rd8(data + static_cast<uint32_t>(i)) != mine[i]) {
            wr8(data + static_cast<uint32_t>(i), mine[i]);
            written++;
        }
    }
    log::write("online", "shared story progress: chapter %u -> %u, %zu bytes", chapter, save_chapter(mine.data()), written);
    g_frames = 0;
}

}
