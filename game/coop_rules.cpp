#include "coop_rules.h"

#include <algorithm>
#include <cstring>

namespace wp::game {

namespace {

constexpr uint32_t kStoryBytes = 0x1190;
constexpr uint32_t kSaveBytes = 0x14c0;
constexpr uint32_t kFriendship = 0x28;
constexpr uint32_t kFriendshipStride = 8;
constexpr uint32_t kFriendshipSlots = 198;
constexpr uint32_t kCollection = 0x1071;
constexpr uint32_t kCollectionItems = 28;
constexpr uint32_t kQuills = 0x10c0;
constexpr uint32_t kQuillBytes = 8;
constexpr uint32_t kHeroes = 0x14a8;
constexpr uint16_t kFriendPoints = 100;
constexpr uint16_t kLastChapter = 10999;

uint16_t be16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0] << 8 | p[1]);
}

bool raise(uint8_t& mine, uint8_t value) {
    if ((mine | value) == mine) {
        return false;
    }
    mine |= value;
    return true;
}

bool merge_items(uint8_t* mine, const uint8_t* theirs) {
    bool changed = false;
    for (uint32_t slot = 0; slot < kFriendshipSlots; slot++) {
        uint32_t at = kFriendship + slot * kFriendshipStride;
        if (be16(theirs + at) > be16(mine + at)) {
            std::memcpy(mine + at, theirs + at, kFriendshipStride);
            changed = true;
        }
    }
    for (uint32_t item = 0; item < kCollectionItems; item++) {
        uint32_t at = kCollection + 2 * item;
        if (be16(theirs + at) > be16(mine + at)) {
            std::memcpy(mine + at, theirs + at, 2);
            changed = true;
        }
    }
    for (uint32_t i = 0; i < kQuillBytes; i++) {
        changed |= raise(mine[kQuills + i], theirs[kQuills + i]);
    }
    changed |= raise(mine[kHeroes], theirs[kHeroes]);
    return changed;
}

}

bool shared_step(uint32_t list, const std::string& name) {
    constexpr uint32_t kEnterZone = 0;
    constexpr uint32_t kCheckObject = 2;
    constexpr uint32_t kBackFromAttraction = 3;
    if (list == kEnterZone || list == kBackFromAttraction) {
        return false;
    }
    bool chapter = name.size() > 7 && name.compare(0, 7, "Chapter") == 0 && name[7] >= '0' && name[7] <= '9';
    return chapter || (list == kCheckObject && name.compare(0, 2, "Tk") == 0);
}

int vote_result(std::vector<Vote> votes) {
    std::sort(votes.begin(), votes.end(), [](const Vote& a, const Vote& b) { return a.place < b.place; });
    auto count = [&](const Vote& vote) { return std::count_if(votes.begin(), votes.end(), [&](const Vote& other) { return other.answer == vote.answer; }); };
    return std::max_element(votes.begin(), votes.end(), [&](const Vote& a, const Vote& b) { return count(a) < count(b); })->answer;
}

size_t event_to_drop(const std::vector<presence::Event>& events) {
    for (size_t i = 0; i < events.size(); i++) {
        if (events[i].kind != kSharedHit && events[i].kind != kAttractionResult && events[i].kind != kSharedWin && events[i].kind != kSharedStep) {
            return i;
        }
    }
    return 0;
}

uint16_t save_chapter(const uint8_t* save) {
    return be16(save);
}

bool plausible_save(const uint8_t* save) {
    return save_chapter(save) <= kLastChapter;
}

bool won_beyond(const uint8_t* mine, const uint8_t* theirs) {
    if (save_chapter(theirs) > save_chapter(mine)) {
        return true;
    }
    for (uint32_t slot = 0; slot < kFriendshipSlots; slot++) {
        uint32_t at = kFriendship + slot * kFriendshipStride;
        if (be16(theirs + at) >= kFriendPoints && be16(mine + at) < kFriendPoints) {
            return true;
        }
    }
    return false;
}

bool merge_progress(uint8_t* mine, const uint8_t* theirs) {
    if (save_chapter(theirs) <= save_chapter(mine)) {
        return merge_items(mine, theirs);
    }
    uint8_t before[kSaveBytes];
    std::memcpy(before, mine, kSaveBytes);
    std::memcpy(mine, theirs, kStoryBytes);
    merge_items(mine, before);
    raise(mine[kHeroes], theirs[kHeroes]);
    return true;
}

}
