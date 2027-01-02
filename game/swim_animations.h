#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace wp::game::swim {

bool build();
bool built();
uint32_t length(const std::string& name);
std::vector<uint8_t> with_swim_animations(const std::vector<uint8_t>& donor, const std::vector<uint8_t>& hero, bool belly);

}
