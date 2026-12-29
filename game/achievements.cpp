#include "addresses.h"
#include "achievements.h"

#include "achievement_rules.h"
#include "modifiers.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <vector>

#include "wp/achievements.h"
#include "wp/game.h"
#include "wp/hint.h"
#include "wp/memory.h"
#include "wp/save_backup.h"
#include "wp/settings.h"
#include "wp/ui_text.h"

namespace wp::game {

namespace {

using namespace address;
constexpr uint32_t kDiscName = 0x80000000; // Its first four letters, which also name the folder of the save.
constexpr uint64_t kCheckFrames = 60;
constexpr size_t kLoadedChanges = 64;
constexpr int kNoCheat = 100;

bool cheating() {
    static const settings::LiveFlag hard("game.hard_mode", "WP_HARD_MODE");
    if (hard()) {
        return false;
    }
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

std::string loaded_slot(const std::vector<uint8_t>& now) {
    std::string best;
    size_t best_same = 0;
    for (const char* slot : {"GD0", "GD1"}) {
        std::ifstream file(std::filesystem::path(description().nand_directory) / saves::save_relative(rd32(kDiscName)) / slot, std::ios::binary);
        std::vector<uint8_t> saved(now.size(), 0);
        if (!file.read(reinterpret_cast<char*>(saved.data()), static_cast<std::streamsize>(saved.size()))) {
            continue;
        }
        size_t same = 0;
        for (size_t i = 0; i < now.size(); i++) {
            same += now[i] == saved[i];
        }
        if (same > best_same) {
            best_same = same;
            best = slot;
        }
    }
    return best;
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

void achievements_frame(Cpu& c, bool park, bool title) {
    static uint64_t frame = 0;
    static std::vector<uint8_t> last;
    static std::set<std::string> sent;
    static bool casual = false;
    static std::string slot;
    static bool frozen = false;
    static std::set<std::string> kept;
    if (frame++ == 0) {
        achievements::start("wii", "wondersbeyondrecomp");
        std::vector<uint8_t> empty(kSaveDataSize + 4 * kSpecies, 0);
        publish(achievement_states(empty.data(), empty.data(), empty.data()), false);
    }
    if (frame % kCheckFrames != 0) {
        return;
    }
    achievements::poll();
    if (title) {
        slot.clear();
        frozen = false;
        last.clear();
        achievements::set_locked(false);
        achievements::set_playing(false);
    }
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
    std::vector<Achievement> states = achievement_states(now.data(), host(kSpeciesSlots), host(kSpeciesGroups));
    if (loaded) {
        sent.clear();
        slot = loaded_slot(now);
        std::vector<std::string> earned;
        frozen = !slot.empty() && achievements::cheated_save(slot, earned);
        kept = std::set<std::string>(earned.begin(), earned.end());
        bool same_save = std::all_of(kept.begin(), kept.end(), [&](const std::string& name) {
            return std::any_of(states.begin(), states.end(), [&](const Achievement& state) { return state.earned && name == state.name; });
        });
        if (frozen && !same_save) {
            achievements::clear_cheated(slot);
            frozen = false;
            kept.clear();
        }
    }
    bool cheats = cheating();
    if (!frozen && cheats && !slot.empty()) {
        frozen = true;
        kept.clear();
        std::vector<std::string> earned;
        for (const Achievement& state : states) {
            if (state.earned) {
                kept.insert(state.name);
                earned.push_back(state.name);
            }
        }
        achievements::mark_cheated(slot, earned);
    }
    if (!casual && (cheats || frozen)) {
        casual = true;
        achievements::casual("cheats");
    }
    if (frozen) {
        for (Achievement& state : states) {
            state.earned = state.earned && kept.count(state.name) != 0;
        }
    }
    achievements::set_locked(frozen);
    achievements::set_playing(!slot.empty());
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
