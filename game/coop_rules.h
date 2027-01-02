#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "wp/presence.h"

namespace wp::game {

constexpr uint32_t kSharedHit = 11;
constexpr uint32_t kAttractionResult = 12;
constexpr uint32_t kSharedWin = 13;
constexpr uint32_t kSharedStep = 14;

bool step_of_arrival(uint32_t list);
bool shared_step(uint32_t list, const std::string& name);
struct Vote {
    uint32_t place;
    int answer;
};
int vote_result(std::vector<Vote> votes);
class NpcLeads {
public:
    void clear() { m_leads.clear(); }
    void heard(uint32_t number, uint32_t player, uint16_t term, uint64_t step);
    bool decide(uint32_t number, uint32_t own, bool nearest, float own_gap, float leader_gap, uint64_t wait, uint64_t step);
    void take(uint32_t number, uint32_t own, uint64_t step);
    uint32_t leader(uint32_t number) const;
    uint16_t term(uint32_t number) const;

private:
    struct Lead {
        uint32_t player = 0;
        uint16_t term = 0;
        uint64_t heard = 0;
        uint64_t since = 0;
    };
    std::map<uint32_t, Lead> m_leads;
};

size_t event_to_drop(const std::vector<presence::Event>& events);
struct Arrival {
    uint16_t point = 0;
    uint8_t kind = 0;
};
Arrival arrival_in(const uint8_t* save, uint32_t zone);
uint16_t save_chapter(const uint8_t* save);
bool plausible_save(const uint8_t* save);
bool merge_progress(uint8_t* mine, const uint8_t* theirs);
bool won_beyond(const uint8_t* mine, const uint8_t* theirs);

}
