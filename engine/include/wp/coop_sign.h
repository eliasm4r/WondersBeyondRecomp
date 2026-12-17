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

struct Home {
    std::string title;
    bool join = false;
    int selected = 0;
    std::string items[2][2];
    std::string name_label;
    std::string name;
    std::string modify;
    bool editing_name = false;
    std::string code_label;
    std::string code;
    std::string join_button;
    std::string hint;
    std::string status;
    std::vector<std::pair<std::string, std::string>> keys;
};

options::Image render_home(int width, int height, const Home& home);

}
