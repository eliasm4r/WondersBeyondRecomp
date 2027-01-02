#pragma once

#include <functional>
#include <string>
#include <vector>

#include "wp/perf.h"

namespace wp::auto_setup {

struct Choice {
    int effects = 0;
    int scale = 0;

    bool operator==(const Choice& other) const { return effects == other.effects && scale == other.scale; }
};

// From the most beautiful to the lightest.
std::vector<Choice> choices(bool effects, int automatic_scale);
/// The pictures keep up with this rate, however busy the card looks.
bool held(const perf::Sample& sample, double rate);
bool smooth(const perf::Sample& sample, double rate);

bool available();
bool running();
void start();
void step(const perf::Sample& sample);

}
