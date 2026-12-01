#include "achievement_rules.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <utility>

namespace wp::game {

namespace {

constexpr int kHeroes = 4;
constexpr uint32_t kFriendship = 0x28;
constexpr uint32_t kFriendshipStride = 8;
constexpr int kFriendPoints = 100;
constexpr uint32_t kCollection = 0x1071;
constexpr int kCollectionItems = 28;
constexpr uint32_t kQuills = 0x10c0;
constexpr int kQuillCount = 40;
constexpr uint32_t kCounters = 0x1190;
constexpr uint32_t kCounterStride = 0x90;
constexpr uint32_t kHeroFlags = 0x1410;
constexpr uint32_t kHeroFlagStride = 0x18;
constexpr uint32_t kWallet = 0x1474;
constexpr uint32_t kPortals = 0x1478;
constexpr uint32_t kPower = 0x1491;
constexpr std::array<uint8_t, 5> kHighestPower = {3, 2, 3, 3, 3};

constexpr int kDashHits = 0x06;
constexpr int kGreetings = 0x0d;
constexpr int kPhotos = 0x16;
constexpr int kBerriesCollected = 0x17;
constexpr int kPlantsScattered = 0x1a;
constexpr int kObjectsBroken = 0x1b;
constexpr int kGoals = 0x1c;
constexpr int kObjectHits = 0x21;

constexpr int kFirstAttraction = 0;
constexpr int kFirstChase = 4;
constexpr int kLastChase = 44;
constexpr int kFirstBattle = 45;
constexpr int kTournament = 166;
constexpr int kFirstExplorer = 167;
constexpr int kLastExplorer = 178;

struct Milestone {
    int chapter;
    const char* name;
};

constexpr Milestone kStory[] = {
    {1000, "story_start"},  {1147, "hero_oshawott"}, {1285, "boss_1"}, {3000, "area_1"},       {3090, "hero_snivy"},
    {3290, "boss_2"},       {4000, "area_2"},        {4050, "all_heroes"}, {4180, "boss_3"},   {5000, "area_3"},
    {5240, "boss_4"},       {5300, "area_4"},        {5410, "boss_darkrai"}, {6000, "story_done"},
};

constexpr std::pair<const char*, int> kTiers[] = {
    {"boss_1", 1},           {"area_1", 1},          {"area_2", 1},           {"all_heroes", 1},      {"area_3", 1},
    {"area_4", 1},           {"friends_50", 1},      {"photos_100", 1},       {"attack_max", 1},      {"object_hits_100", 1},
    {"goals_100", 1},        {"berries_10000", 1},   {"attraction_cake", 1},  {"attraction_dance", 1}, {"attraction_bash", 1},
    {"attraction_flight", 1}, {"boss_2", 2},         {"boss_3", 2},           {"boss_4", 2},          {"boss_darkrai", 2},
    {"story_done", 2},       {"friends_100", 2},     {"attacks_all_max", 2},  {"berries_collected_50000", 2}, {"dash_hits_500", 2},
    {"attractions_all_first", 2}, {"explorer", 2},   {"portal_cove", 2},      {"portal_arbor", 2},    {"portal_crag", 2},
    {"portal_tech", 2},      {"friends_all", 3},     {"quills_all", 3},       {"collection_all", 3},  {"berries_max", 2},
    {"chases_all", 3},       {"battles_all", 3},     {"tournament", 3},
};

uint32_t be32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) << 24 | static_cast<uint32_t>(p[1]) << 16 | static_cast<uint32_t>(p[2]) << 8 | p[3];
}

bool bit(const uint8_t* words, int index) {
    return (be32(words + 4 * (index >> 5)) >> (index & 31)) & 1;
}

int64_t counter(const uint8_t* save, int key) {
    int64_t total = 0;
    for (int hero = 0; hero < kHeroes; hero++) {
        total += static_cast<int32_t>(be32(save + kCounters + hero * kCounterStride + key * 4));
    }
    return total;
}

bool hero_flag(const uint8_t* save, int index) {
    for (int hero = 0; hero < kHeroes; hero++) {
        if (bit(save + kHeroFlags + hero * kHeroFlagStride, index)) {
            return true;
        }
    }
    return false;
}

int hero_flags(const uint8_t* save, int first, int last) {
    int count = 0;
    for (int i = first; i <= last; i++) {
        count += hero_flag(save, i);
    }
    return count;
}

}

int achievement_tier(const char* name) {
    for (const auto& [key, tier] : kTiers) {
        if (std::strcmp(key, name) == 0) {
            return tier;
        }
    }
    return 0;
}

std::vector<Achievement> achievement_states(const uint8_t* save, const uint8_t* species_slots, const uint8_t* species_groups) {
    std::vector<Achievement> earned;
    auto add = [&](bool done, const char* name) { earned.push_back({name, done, 0, 0}); };
    auto count = [&](int64_t value, int64_t goal, const char* name) {
        earned.push_back({name, value >= goal, static_cast<int>(std::clamp<int64_t>(value, 0, goal)), static_cast<int>(goal)});
    };

    int chapter = save[0] << 8 | save[1];
    for (const Milestone& milestone : kStory) {
        add(chapter >= milestone.chapter, milestone.name);
    }

    int friends = 0;
    int befriendable = 0;
    for (int i = 0; i < kSpecies; i++) {
        if (species_groups[i] == 0) {
            continue;
        }
        befriendable++;
        uint32_t at = kFriendship + be32(species_slots + 4 * i) * kFriendshipStride;
        if (at + 2 <= kSaveDataSize) {
            friends += (save[at] << 8 | save[at + 1]) >= kFriendPoints;
        }
    }
    add(friends >= 1, "friends_1");
    count(friends, 10, "friends_10");
    count(friends, 50, "friends_50");
    count(friends, 100, "friends_100");
    count(befriendable > 0 ? friends : -1, befriendable, "friends_all");

    int quills = 0;
    for (int i = 0; i < kQuillCount; i++) {
        quills += bit(save + kQuills, i);
    }
    add(quills >= 1, "quill_first");
    count(quills, kQuillCount, "quills_all");

    int items = 0;
    for (int i = 0; i < kCollectionItems; i++) {
        items += save[kCollection + 2 * i] != 0;
    }
    count(items, kCollectionItems, "collection_all");

    bool one_highest = false;
    int highest_count = 0;
    for (int hero = 0; hero < kHeroes; hero++) {
        for (size_t kind = 0; kind < kHighestPower.size(); kind++) {
            bool highest = save[kPower + hero * kHighestPower.size() + kind] >= kHighestPower[kind];
            one_highest = one_highest || highest;
            highest_count += highest;
        }
    }
    add(one_highest, "attack_max");
    count(highest_count, kHeroes * static_cast<int>(kHighestPower.size()), "attacks_all_max");

    add(counter(save, kPhotos) >= 1, "photo_first");
    count(counter(save, kPhotos), 100, "photos_100");
    count(counter(save, kBerriesCollected), 50000, "berries_collected_50000");
    count(counter(save, kPlantsScattered), 100, "plants_100");
    count(counter(save, kDashHits), 500, "dash_hits_500");
    count(counter(save, kObjectsBroken), 100, "objects_broken_100");
    count(counter(save, kObjectHits), 100, "object_hits_100");
    count(counter(save, kGoals), 100, "goals_100");
    count(counter(save, kGreetings), 100, "greetings_100");

    int32_t wallet = static_cast<int32_t>(be32(save + kWallet));
    count(wallet, 10000, "berries_10000");
    count(wallet, 30000, "berries_max");

    const char* attractions[] = {"attraction_cake", "attraction_dance", "attraction_bash", "attraction_flight"};
    for (int i = 0; i < 4; i++) {
        add(hero_flag(save, kFirstAttraction + i), attractions[i]);
    }
    count(hero_flags(save, kFirstAttraction, kFirstAttraction + 3), 4, "attractions_all_first");

    int chases = hero_flags(save, kFirstChase, kLastChase);
    add(chases >= 1, "chase_win");
    count(chases, kLastChase - kFirstChase + 1, "chases_all");
    int battles = hero_flags(save, kFirstBattle, kTournament);
    add(battles >= 1, "battle_win");
    count(battles, kTournament - kFirstBattle + 1, "battles_all");
    add(hero_flag(save, kTournament), "tournament");
    count(hero_flags(save, kFirstExplorer, kLastExplorer), kLastExplorer - kFirstExplorer + 1, "explorer");

    const char* portals[] = {"portal_cove", "portal_arbor", "portal_crag", "portal_tech"};
    for (int i = 0; i < 4; i++) {
        count(static_cast<int32_t>(be32(save + kPortals + 4 * i)), 50000, portals[i]);
    }
    return earned;
}

}
