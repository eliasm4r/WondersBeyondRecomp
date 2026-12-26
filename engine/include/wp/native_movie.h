#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace wp::native_movie {

struct Planes {
    const uint8_t* data[3];
    unsigned width[3];
    unsigned height[3];
    unsigned stride[3];
};

bool step(const std::string& name);
void step_silently();
bool active();
void newest(uint32_t& sequence, const std::function<void(const Planes&)>& use);

}
