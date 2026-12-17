#pragma once

#include <string>
#include <vector>

#include "wp/options.h"

namespace wp::coop_sign {

options::Image render(int client_height, bool selected, bool pad, const std::string& title, const std::string& action);

struct Card {
    std::string name;
    int hero = -1;
    bool ready = false;
    bool host = false;
    bool own = false;
};

struct Lobby {
    std::string title;
    std::vector<Card> cards;
    std::vector<std::string> heroes;
    std::string host_tag;
    std::string waiting;
    std::string status;
    std::string button;
    bool button_on = false;
    std::vector<std::pair<std::string, std::string>> keys;
};

options::Image render_lobby(int width, int height, const Lobby& lobby);

}
