#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace wp::presence {

constexpr size_t kMostEvents = 11;
constexpr size_t kMostNpcs = 7;
constexpr size_t kKeptNpcs = 64;
constexpr size_t kChatCharacters = 100;
constexpr size_t kChatBytes = 160;
constexpr size_t kProgressChunk = 64;

enum Waiting : uint8_t {
    kNotWaiting = 0,
    kWaitingExit = 1,
    kWaitingScene = 2,
    kWaitingAttraction = 3,
    kWaitingChallenge = 4,
    kAloneAtAttraction = 5,
};

std::string clean_chat(const std::string& text);

struct Event {
    uint32_t serial = 0;
    uint32_t kind = 0;
    uint32_t id = 0;
    uint32_t a = 0;
    uint32_t b = 0;
    uint32_t c = 0;
    uint32_t d = 0;
    float f1 = 0.0f;
    float f2 = 0.0f;
    std::array<float, 3> offset{};
    std::array<float, 3> vector{};
};

struct Npc {
    uint32_t number = 0;
    std::array<float, 3> position{};
    float heading = 0.0f;
    uint16_t term = 0;
    uint16_t motion = 0;
    uint8_t motion_serial = 0;
    uint32_t sent_ms = 0;
    uint32_t packet = 0;
};

bool npc_in_reach(const Npc& npc);

std::vector<Npc> pick_npcs(const std::vector<Npc>& moving, const std::vector<Npc>& still, std::map<uint32_t, uint32_t>& sent, uint32_t turn);

constexpr size_t kInputFrames = 16;

struct Input {
    uint16_t buttons = 0;
    int16_t x = 0;
    int16_t y = 0;
    bool operator==(const Input&) const = default;
};

struct Pose {
    std::array<float, 3> rotation{};
    uint32_t character = 0;
    std::string motion;
    uint32_t motion_flags = 0;
    uint32_t motion_serial = 0;
    uint32_t color = 0;
    std::vector<Event> events;
    uint32_t sent_ms = 0;
    uint32_t chat_serial = 0;
    uint32_t chat_quick = 0;
    std::string chat_text;
    uint8_t waiting = kNotWaiting;
    bool skip = false;
    bool holds = false;
    bool ready = false;
    bool launch = false;
    uint32_t talk = 0;
    uint32_t boxes_read = 0;
    uint32_t answer = 0;
    uint32_t story = 0;
    std::vector<Npc> npcs;
    uint32_t buttons = 0;
    uint32_t input_frame = 0;
    std::array<Input, kInputFrames> inputs{};
    uint16_t progress_index = 0;
    uint16_t progress_total = 0;
    uint32_t progress_hash = 0;
    std::array<uint8_t, kProgressChunk> progress_chunk{};
};

struct Snapshot {
    double time = 0.0;
    std::array<float, 3> position{};
    std::array<float, 3> rotation{};
};

Snapshot snapshot_at(const std::vector<Snapshot>& snapshots, double time, float teleport);
void add_snapshot(std::vector<Snapshot>& snapshots, const Snapshot& snapshot, size_t kept, float spike);

struct Peer {
    uint32_t id = 0;
    uint32_t sequence = 0;
    uint32_t zone = 0;
    std::array<float, 3> position{};
    Pose pose;
    std::string name;
    double seen = 0.0;
    bool hosting = false;
    uint32_t clock = 0;
    uint32_t echo_id = 0;
    uint32_t echo_time = 0;
    uint32_t echo_hold = 0;
    int ping_ms = -1;
};

class Link {
public:
    Link();
    ~Link();
    Link(const Link&) = delete;
    Link& operator=(const Link&) = delete;

    bool host(uint16_t port, const std::string& name);
    bool join(const std::string& address, uint16_t port, const std::string& name);
    bool open_room(bool hosting, uint16_t port, const std::string& name);
    void add_target(const std::string& endpoint, double seconds);
    void ask_stun(const std::vector<std::string>& servers);
    std::string mapped() const;
    bool symmetric() const;
    std::string local() const;
    static std::vector<std::string> stun_servers();
    void send(const std::array<float, 3>& position, uint32_t zone = 0, const Pose& pose = {});
    void pump(double now);
    void use_relay(std::function<void(const uint8_t*, size_t)> out);
    void relay_packet(const uint8_t* data, size_t size);
    const std::vector<Peer>& peers() const { return m_peers; }
    uint16_t port() const;
    uint32_t id() const;
    void set_version(const std::string& version);
    std::string other_version() const;
    void goodbye();
    bool host_left() const;
    bool host_present() const;
    void reset_route();

private:
    void accept(const uint8_t* data, size_t size, const void* source, bool relayed);

    struct Impl;
    Impl* m_impl;
    std::vector<Peer> m_peers;
};

}
