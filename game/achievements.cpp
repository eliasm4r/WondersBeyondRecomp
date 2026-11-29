#include "achievements.h"

#include "achievement_rules.h"
#include "modifiers.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <set>
#include <string>
#include <vector>

#include "wp/achievements.h"
#include "wp/memory.h"
#include "wp/settings.h"

namespace wp::game {

namespace {

constexpr uint32_t kSpeciesSlots = 0x80413a20;
constexpr uint32_t kSpeciesGroups = 0x80412cf8;
constexpr uint64_t kCheckFrames = 60;
constexpr size_t kLoadedChanges = 64;
constexpr int kNoCheat = 100;

bool cheating() {
    static const std::array<settings::LiveNumber, 7> cheats = {
        settings::LiveNumber("cheats.berries", "WP_CHEAT_BERRIES"),         settings::LiveNumber("cheats.prices", "WP_CHEAT_PRICES"),
        settings::LiveNumber("cheats.chase_speed", "WP_CHEAT_CHASE_SPEED"), settings::LiveNumber("cheats.damage_dealt", "WP_CHEAT_DAMAGE_DEALT"),
        settings::LiveNumber("cheats.damage_taken", "WP_CHEAT_DAMAGE_TAKEN"), settings::LiveNumber("cheats.run_speed", "WP_CHEAT_RUN_SPEED"),
        settings::LiveNumber("cheats.jump", "WP_CHEAT_JUMP")};
    for (const settings::LiveNumber& cheat : cheats) {
        if (cheat() != kNoCheat) {
            return true;
        }
    }
    return false;
}

}

void achievements_frame(Cpu& c, bool park) {
    static uint64_t frame = 0;
    static std::vector<uint8_t> last;
    static std::set<std::string> sent;
    static bool casual = false;
    if (frame++ == 0) {
        achievements::start("wii", "wondersbeyondrecomp");
    }
    if (!park || frame % kCheckFrames != 0) {
        return;
    }
    uint32_t data = save_data(c);
    if (!data) {
        return;
    }
    std::vector<uint8_t> now(host(data), host(data) + kSaveDataSize);
    size_t changes = kLoadedChanges;
    if (last.size() == now.size()) {
        changes = 0;
        for (size_t i = 0; i < now.size(); i++) {
            changes += now[i] != last[i];
        }
    }
    last = now;
    bool loaded = changes >= kLoadedChanges;
    if (loaded) {
        sent.clear();
    }
    if (!casual && cheating()) {
        casual = true;
        achievements::casual("cheats");
    }
    bool told = false;
    for (const char* name : earned_achievements(now.data(), host(kSpeciesSlots), host(kSpeciesGroups))) {
        if (!sent.insert(name).second) {
            continue;
        }
        if (loaded && !told) {
            told = true;
            achievements::save_loaded(frame);
        }
        achievements::event(name, frame);
    }
}

}
