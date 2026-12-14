#include "coop.h"
#include "achievement_rules.h"
#include "coop_rules.h"
#include "modifiers.h"

#include <cstdint>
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
std::vector<std::pair<uint32_t, std::vector<uint8_t>>> g_received;

std::vector<uint8_t> read_save(uint32_t data) {
    std::vector<uint8_t> save(kSaveDataSize);
    for (size_t i = 0; i < save.size(); i++) {
        save[i] = rd8(data + static_cast<uint32_t>(i));
    }
    return save;
}

}

void coop_frame(Cpu& c) {
    if (!online::running()) {
        g_received.clear();
        g_frames = 0;
        return;
    }
    for (auto& [id, save] : online::take_progress()) {
        if (save.size() < kSaveDataSize) {
            continue;
        }
        save.resize(kSaveDataSize);
        log::write("online", "story progress received from a player (chapter %u)", save_chapter(save.data()));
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
    if (g_frames++ % kShareEveryFrames != 0) {
        return;
    }
    if (uint32_t data = save_data(c)) {
        online::set_progress(read_save(data));
    }
}

uint32_t coop_zone_to_join(Cpu& c) {
    uint32_t data = save_data(c);
    if (!data || g_received.empty() || !online::running()) {
        return 0;
    }
    uint16_t best = rd16(data);
    uint32_t zone = 0;
    for (const presence::Peer& peer : online::peers()) {
        for (const auto& entry : g_received) {
            uint16_t chapter = save_chapter(entry.second.data());
            if (entry.first == peer.id && peer.zone != 0 && (chapter > best || (chapter == best && peer.hosting && zone == 0))) {
                best = chapter;
                zone = peer.zone;
            }
        }
    }
    return zone != disc::current_field() ? zone : 0;
}

void coop_before_field_load(Cpu& c) {
    uint32_t data = save_data(c);
    if (!data || g_received.empty() || !online::running()) {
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
