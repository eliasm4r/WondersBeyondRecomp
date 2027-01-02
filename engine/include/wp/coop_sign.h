#pragma once

#include <string>

#include "wp/options.h"

namespace wp::coop_sign {

options::Image render(int client_height, bool selected, const std::string& pad, const std::string& title, const std::string& action);

}
