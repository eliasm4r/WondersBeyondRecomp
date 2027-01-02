#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "wp/presence.h"

namespace wp::online {

enum class State { Off, Connecting, Hosting, Joined, Failed };
enum class Problem { None, NoInternet, NoRoom, Full, Blocked, Server, Version, HostLeft, Lost };

struct Notice {
    enum class Kind { Joined, Left, Zone, Version };
    Kind kind = Kind::Joined;
    std::string name;
    uint32_t zone = 0;
};

struct Chat {
    uint32_t id = 0;
    std::string name;
    uint32_t quick = 0;
    std::string text;
};

constexpr uint16_t kPort = 47917;
constexpr size_t kCodeLength = 6;

bool valid_address(const std::string& address);
bool valid_code(const std::string& code);
std::string clean_code(const std::string& text);
bool host(const std::string& name, uint16_t port = kPort, bool use_room = true);
bool join(const std::string& target, const std::string& name, uint16_t port = kPort);
void leave();
void start_from_environment();
void update(const std::array<float, 3>& position, uint32_t zone, const presence::Pose& pose = {});
std::vector<presence::Peer> peers();
State state();
Problem problem();
bool running();
void set_synced(bool synced);
bool synced();
size_t others();
std::string room_code();
std::string local_address();
uint64_t version();
std::vector<Notice> take_notices();
bool send_chat(uint32_t quick, const std::string& text);
std::vector<Chat> take_chat();
std::string other_version();
bool reconnecting();
void say_goodbye();
void set_waiting(uint8_t waiting);
void set_skip(bool skip);
void set_holds(bool holds);
bool holds();
void set_zone(uint32_t zone);
void set_talk(uint32_t talk, uint32_t boxes_read, uint32_t answer = 0);
void set_npcs(uint32_t story, const std::vector<presence::Npc>& moving, const std::vector<presence::Npc>& still);
void set_position(const std::array<float, 3>& position);
void set_lobby(bool ready, bool launch);
void set_buttons(uint32_t held);
void set_input(uint32_t frame, const presence::Input& input);
bool peer_input(uint32_t id, uint32_t frame, presence::Input& input);
void set_progress(const std::vector<uint8_t>& data);
std::vector<std::pair<uint32_t, std::vector<uint8_t>>> take_progress();
inline constexpr const char* kColorNames[] = {"auto", "yellow", "blue", "green", "red", "purple", "orange", "pink", "white"};

uint32_t player_color(uint32_t id);
uint32_t colors_taken();
uint32_t color_value(uint32_t index);
uint32_t own_id();
void own_state(std::string& name, uint32_t& character, uint32_t& zone);

}
