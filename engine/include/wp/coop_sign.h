#pragma once

#include <string>

#include "wp/options.h"

namespace wp::coop_sign {

options::Image render(int client_height, bool selected, bool pad, const std::string& title, const std::string& action);

}
