#include "achievement_rules.h"

#include <array>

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

std::vector<const char*> earned_achievements(const uint8_t* save, const uint8_t* species_slots, const uint8_t* species_groups) {
    std::vector<const char*> earned;
    auto add = [&](bool done, const char* name) {
        if (done) {
            earned.push_back(name);
        }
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
    add(friends >= 10, "friends_10");
    add(friends >= 50, "friends_50");
    add(friends >= 100, "friends_100");
    add(befriendable > 0 && friends == befriendable, "friends_all");

    int quills = 0;
    for (int i = 0; i < kQuillCount; i++) {
        quills += bit(save + kQuills, i);
    }
    add(quills >= 1, "quill_first");
    add(quills == kQuillCount, "quills_all");

    int items = 0;
    for (int i = 0; i < kCollectionItems; i++) {
        items += save[kCollection + 2 * i] != 0;
    }
    add(items == kCollectionItems, "collection_all");

    bool one_highest = false;
    bool all_highest = true;
    for (int hero = 0; hero < kHeroes; hero++) {
        for (size_t kind = 0; kind < kHighestPower.size(); kind++) {
            bool highest = save[kPower + hero * kHighestPower.size() + kind] >= kHighestPower[kind];
            one_highest = one_highest || highest;
            all_highest = all_highest && highest;
        }
    }
    add(one_highest, "attack_max");
    add(all_highest, "attacks_all_max");

    add(counter(save, kPhotos) >= 1, "photo_first");
    add(counter(save, kPhotos) >= 100, "photos_100");
    add(counter(save, kBerriesCollected) >= 50000, "berries_collected_50000");
    add(counter(save, kPlantsScattered) >= 100, "plants_100");
    add(counter(save, kDashHits) >= 500, "dash_hits_500");
    add(counter(save, kObjectsBroken) >= 100, "objects_broken_100");
    add(counter(save, kObjectHits) >= 100, "object_hits_100");
    add(counter(save, kGoals) >= 100, "goals_100");
    add(counter(save, kGreetings) >= 100, "greetings_100");

    int32_t wallet = static_cast<int32_t>(be32(save + kWallet));
    add(wallet >= 10000, "berries_10000");
    add(wallet >= 99999, "berries_max");

    const char* attractions[] = {"attraction_1_first", "attraction_2_first", "attraction_3_first", "attraction_4_first"};
    for (int i = 0; i < 4; i++) {
        add(hero_flag(save, kFirstAttraction + i), attractions[i]);
    }
    add(hero_flags(save, kFirstAttraction, kFirstAttraction + 3) == 4, "attractions_all_first");

    int chases = hero_flags(save, kFirstChase, kLastChase);
    add(chases >= 1, "chase_win");
    add(chases == kLastChase - kFirstChase + 1, "chases_all");
    int battles = hero_flags(save, kFirstBattle, kTournament);
    add(battles >= 1, "battle_win");
    add(battles == kTournament - kFirstBattle + 1, "battles_all");
    add(hero_flag(save, kTournament), "tournament");
    add(hero_flags(save, kFirstExplorer, kLastExplorer) == kLastExplorer - kFirstExplorer + 1, "explorer");

    const char* portals[] = {"portal_cove", "portal_arbor", "portal_crag", "portal_tech"};
    for (int i = 0; i < 4; i++) {
        add(static_cast<int32_t>(be32(save + kPortals + 4 * i)) >= 50000, portals[i]);
    }
    return earned;
}

}
