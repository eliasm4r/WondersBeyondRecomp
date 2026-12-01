#include "achievements.h"

#include "achievement_rules.h"
#include "modifiers.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <set>
#include <string>
#include <vector>

#include "wp/achievements.h"
#include "wp/hint.h"
#include "wp/memory.h"
#include "wp/settings.h"
#include "wp/ui_text.h"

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

void publish(const std::vector<Achievement>& states, bool from_save) {
    std::vector<achievements::State> shown;
    for (const Achievement& state : states) {
        shown.push_back({state.name, state.earned, state.progress, state.goal, achievement_tier(state.name)});
    }
    achievements::publish(std::move(shown), from_save);
}

void announce(const char* name, const std::vector<Achievement>& states) {
    achievements::unlocked(name);
    if (achievements::quiet()) {
        return;
    }
    std::string key = std::string("ach.") + name;
    int earned = static_cast<int>(std::count_if(states.begin(), states.end(), [](const Achievement& state) { return state.earned; }));
    hint::toast(ui::label(key.c_str()), ui::label(("help." + key).c_str()), achievement_tier(name), earned, static_cast<int>(states.size()));
}

}

void achievements_frame(Cpu& c, bool park) {
    static uint64_t frame = 0;
    static std::vector<uint8_t> last;
    static std::set<std::string> sent;
    static bool casual = false;
    if (frame++ == 0) {
        achievements::start("wii", "wondersbeyondrecomp");
        std::vector<uint8_t> empty(kSaveDataSize + 4 * kSpecies, 0);
        publish(achievement_states(empty.data(), empty.data(), empty.data()), false);
    }
    if (frame % kCheckFrames != 0) {
        return;
    }
    achievements::poll();
    if (!park) {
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
    std::vector<Achievement> states = achievement_states(now.data(), host(kSpeciesSlots), host(kSpeciesGroups));
    publish(states, true);
    bool told = false;
    for (const Achievement& state : states) {
        if (!state.earned || !sent.insert(state.name).second) {
            continue;
        }
        if (loaded && !told) {
            told = true;
            achievements::save_loaded(frame);
        }
        achievements::event(state.name, frame);
        if (!loaded) {
            announce(state.name, states);
        }
    }
}

}
