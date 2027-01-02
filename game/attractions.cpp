#include "addresses.h"
#include "attractions.h"
#include "achievements.h"
#include "coop.h"
#include "coop_menu.h"
#include "coop_rules.h"
#include "coop_steps.h"
#include "coop_world.h"
#include "modifiers.h"
#include "prompts.h"
#include "puppets.h"

#include <algorithm>
#include <array>
#include <bit>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iterator>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "wp/attraction.h"
#include <map>
#include "wp/canvas.h"
#include "wp/control_names.h"
#include "wp/gx.h"
#include "wp/log.h"
#include "wp/disc.h"
#include "wp/gamepad.h"
#include "wp/hint.h"
#include "wp/input.h"
#include "wp/memory.h"
#include "wp/photo_mode.h"
#include "wp/nand.h"
#include "wp/online.h"
#include "wp/options_window.h"
#include "wp/settings.h"
#include "wp/ui_text.h"

namespace wp::game {

namespace {

using namespace address;
constexpr uint32_t kRemoteConnected = 0x36b4;
constexpr uint32_t kLobbyParameters = 0x38;
constexpr uint32_t kParameterCount = 0xC;
constexpr uint32_t kSaveData = 0x48;
constexpr uint32_t kPreviousScene = 0x120;
constexpr uint32_t kArrivalTime = 0x1e0;
constexpr uint32_t kArrivalPoint = 0x1f6;
constexpr uint32_t kArrivalFieldHigh = 0x1ff;
constexpr uint32_t kArrivalFieldLow = 0x200;
constexpr uint32_t kArrivalKind = 0x201;
constexpr uint32_t kSavePoint = 0x148c;
constexpr uint32_t kSaveArrivalKind = 0x14aa;
constexpr uint32_t kSequencerSingle = 3;
constexpr uint32_t kSaveField = 0x14a6;
constexpr uint32_t kSaveHeroes = 0x14a8;
constexpr uint8_t kAllHeroes = 0x0f;
constexpr uint32_t kNextSceneParameters = 0xac;

enum Scene : int {
    kScenePark = 0,
    kSceneAttraction = 4,
    kSceneLobby = 5,
    kSceneTitle = 6,
};

constexpr attraction::Mode kAttractionModes[] = {attraction::Mode::Aim, attraction::Mode::Dance, attraction::Mode::Shake, attraction::Mode::Fly};
constexpr const char* kAttractionNames[] = {"Cake Contraption", "Dance Inferno", "Power Bash", "Flight of Fancy"};

std::atomic<int> g_scene{-1};
std::atomic<int> g_attraction{-1};
bool g_online_attraction = false;

void update_mode() {
    int scene = g_scene;
    int attraction = g_attraction;
    attraction::Mode mode = attraction::Mode::None;
    if (scene == kSceneAttraction && attraction >= 0 && attraction < 4) {
        mode = kAttractionModes[attraction];
    }
    attraction::set_mode(mode);
}

constexpr uint32_t kDanceScore = 0x1f68;
constexpr uint32_t kBashScore = 0x2d48;
constexpr uint32_t kFlightScore = 0x7df4;
constexpr uint32_t kCakeScore = 0x8d68;
constexpr auto kResultsShown = std::chrono::seconds(15);
constexpr auto kLiveEvery = std::chrono::seconds(1);
int64_t g_attraction_score = -1;
int g_result_attraction = -1;
bool g_result_due = false;
std::vector<std::pair<std::string, uint32_t>> g_results;
std::chrono::steady_clock::time_point g_results_changed{};
bool g_results_on_screen = false;
std::chrono::steady_clock::time_point g_live_sent{};
int64_t g_live_score = -1;

void add_result(const std::string& name, uint32_t score) {
    auto known = std::find_if(g_results.begin(), g_results.end(), [&](const auto& entry) { return entry.first == name; });
    if (known != g_results.end()) {
        known->second = score;
    } else {
        g_results.push_back({name, score});
    }
    g_results_changed = std::chrono::steady_clock::now();
    g_results_on_screen = false;
    log::write("online", "%s scored %u", name.c_str(), score);
}

std::string grouped(uint32_t score) {
    std::string digits = std::to_string(score);
    for (int i = static_cast<int>(digits.size()) - 3; i > 0; i -= 3) {
        digits.insert(static_cast<size_t>(i), " ");
    }
    return digits;
}

void share_score() {
    send_attraction_result(static_cast<uint32_t>(g_result_attraction), static_cast<uint32_t>(g_attraction_score));
    std::string name;
    uint32_t character = 0;
    uint32_t zone = 0;
    online::own_state(name, character, zone);
    add_result(name, static_cast<uint32_t>(g_attraction_score));
}

void send_result(bool park) {
    if (!g_result_due || !park || !coop_on()) {
        return;
    }
    g_result_due = false;
    share_score();
}

void note_results(const char* title) {
    auto ranked = g_results;
    std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    std::vector<std::pair<std::string, std::string>> lines;
    for (size_t i = 0; i < ranked.size(); i++) {
        lines.push_back({std::to_string(i + 1) + ". " + ranked[i].first, grouped(ranked[i].second)});
    }
    hint::scores(ui::label(title), lines);
    g_results_on_screen = true;
}

void show_results() {
    if (g_results.size() < 2 || g_scene != kScenePark || coop_waiting() || g_results_on_screen) {
        return;
    }
    if (std::chrono::steady_clock::now() - g_results_changed > kResultsShown) {
        return;
    }
    note_results("hint.results");
}

void live_scores() {
    if (g_scene != kSceneAttraction || g_attraction_score < 0 || !coop_on() || g_online_attraction) {
        return;
    }
    auto now = std::chrono::steady_clock::now();
    if (now - g_live_sent < kLiveEvery) {
        return;
    }
    g_live_sent = now;
    if (g_attraction_score != g_live_score) {
        g_live_score = g_attraction_score;
        share_score();
    }
    if (g_results.size() >= 2 && !g_results_on_screen) {
        note_results("hint.live_scores");
    }
}

void hide_results() {
    if (g_results_on_screen && g_scene != kSceneAttraction && std::chrono::steady_clock::now() - g_results_changed > kResultsShown) {
        hint::clear_note();
        g_results_on_screen = false;
    }
}

bool guest_text_is(uint32_t address, const char* text) {
    size_t length = std::strlen(text);
    for (size_t i = 0; i <= length; i++) {
        if (rd8(address + static_cast<uint32_t>(i)) != static_cast<uint8_t>(text[i])) {
            return false;
        }
    }
    return true;
}

int g_test_request = 0;
bool g_choosing_hero = false;
bool g_hero_chosen = false;
uint32_t g_field_before_choice = 0;
uint8_t g_heroes_before_choice = 0;
constexpr float kExitReach = 30.0f;
bool g_exit_asked = false;
bool g_attraction_asked = false;
bool g_exit_to_attraction = false;
bool g_exit_held = false;
bool g_exit_taken = false;
bool g_attraction_alone = false;
bool g_exit_loaded = false;
bool g_exit_arrived = false;

constexpr float kAnywhere = 1e9f;
constexpr uint64_t kStoryApartSteps = 120;
constexpr auto kArrivalPatience = std::chrono::seconds(15);
bool g_in_story = false;
uint8_t g_held_for = presence::kNotWaiting;
bool g_held_on_arrival = false;
std::chrono::steady_clock::time_point g_held_since;
uint64_t g_hud_step = 0;
uint64_t g_challenge_step = 0;
uint64_t g_challenge_call = 0;
uint64_t g_challenge_streak = 0;
bool g_challenge_started = false;
constexpr uint64_t kChallengeQuietSteps = 120;
constexpr uint64_t kChallengeGapSteps = 2;
constexpr uint64_t kChallengeSteadySteps = 30;
uint64_t g_story_end_step = 0;
bool g_alone = false;
uint64_t g_alone_step = 0;
constexpr uint64_t kAloneGoneSteps = 300;
constexpr uint32_t kTrainers[] = {5, 7, 9, 122};

uint8_t exit_kind() {
    return g_attraction_alone ? presence::kAloneAtAttraction : g_exit_to_attraction ? presence::kWaitingAttraction : presence::kWaitingExit;
}

bool in_challenge() {
    return g_challenge_step != 0 && g_hud_step - g_challenge_step <= kChallengeQuietSteps;
}

void publish_waiting() {
    online::set_waiting(g_exit_taken ? exit_kind() : g_alone ? presence::kNotWaiting : g_in_story ? presence::kWaitingScene : in_challenge() ? presence::kWaitingChallenge : presence::kNotWaiting);
}

void go_in_alone() {
    g_attraction_alone = true;
    publish_waiting();
}

int exit_waiting_for(const std::array<float, 3>& here, uint8_t kind, float reach = kExitReach, std::vector<uint32_t>* away = nullptr) {
    int missing = 0;
    for (const presence::Peer& peer : online::peers()) {
        if (peer.zone != disc::current_field() || peer.zone == 0) {
            continue;
        }
        float dx = peer.position[0] - here[0];
        float dy = peer.position[1] - here[1];
        float dz = peer.position[2] - here[2];
        bool waiting_elsewhere = peer.pose.waiting != presence::kNotWaiting && peer.pose.waiting != kind;
        bool near = kind == presence::kWaitingExit || dx * dx + dy * dy + dz * dz <= reach * reach;
        if (!waiting_elsewhere && (peer.pose.waiting != kind || !near)) {
            missing++;
            if (away) {
                away->push_back(peer.id);
            }
        }
    }
    return missing;
}

// Two players who took different exits at the same time both leave; the host's zone is joined afterwards.
void leave_by_exit() {
    std::array<float, 3> here = keep_publishing();
    for (const presence::Peer& peer : online::peers()) {
        if (peer.hosting && peer.zone != 0 && peer.zone == disc::current_field() && peer.pose.waiting == presence::kWaitingExit &&
            std::hypot(peer.position[0] - here[0], peer.position[1] - here[1], peer.position[2] - here[2]) > kExitReach) {
            coop_look_for_host();
        }
    }
}

std::vector<uint32_t> players_at_attraction() {
    std::vector<uint32_t> players;
    std::array<float, 3> here = keep_publishing();
    for (const presence::Peer& peer : online::peers()) {
        float dx = peer.position[0] - here[0];
        float dy = peer.position[1] - here[1];
        float dz = peer.position[2] - here[2];
        if (peer.zone != 0 && peer.zone == disc::current_field() && peer.pose.waiting == exit_kind() && dx * dx + dy * dy + dz * dz <= kExitReach * kExitReach) {
            players.push_back(peer.id);
        }
    }
    return players;
}

std::vector<uint32_t> scene_waits_for(Cpu& c, uint8_t kind) {
    std::vector<uint32_t> away;
    exit_waiting_for(keep_publishing(), kind, kAnywhere, &away);
    std::vector<uint32_t> past = away.empty() ? away : coop_players_past(c, kind == presence::kWaitingChallenge);
    std::vector<uint32_t> awaited;
    std::copy_if(away.begin(), away.end(), std::back_inserter(awaited), [&](uint32_t id) { return std::find(past.begin(), past.end(), id) == past.end(); });
    return awaited;
}

void hold_for(uint8_t kind) {
    g_held_for = kind;
    g_held_on_arrival = kind == presence::kWaitingScene && step_on_arrival();
    g_held_since = std::chrono::steady_clock::now();
}

void connect_remotes(Cpu& c, uint32_t players) {
    for (uint32_t i = 0; i < players; i++) {
        wr8(c.r[13] - kRemoteConnected + i, 1);
    }
    call(c, kInputManager);
    call(c, kInputStart);
    for (uint32_t i = 0; i < players; i++) {
        call(c, kRemoteManager);
        c.r[4] = i;
        call(c, kRemoteAdd);
    }
}

void add_scene_parameter_to(Cpu& c, uint32_t list, uint32_t name, uint32_t value) {
    call(c, kSceneManagerGet);
    c.r[3] += list;
    c.r[4] = name;
    c.r[5] = value;
    call(c, kAddSceneParameter);
}

void send_together(Cpu& c) {
    uint32_t players = coop_lobby_players();
    g_online_attraction = true;
    input::set_seats(coop_lobby_seat(), kKeptRemotes);
    connect_remotes(c, players);
    add_scene_parameter_to(c, kLobbyParameters, kLobbyAttractionName, static_cast<uint32_t>(g_attraction));
    add_scene_parameter_to(c, kLobbyParameters, kLobbySkipName, 1);
    add_scene_parameter_to(c, kLobbyParameters, kPlayerNumName, players);
    g_attraction_asked = false;
    log::write("coop", "the attraction is played together by %u players", players);
}

void release_exit() {
    g_exit_held = false;
    clear_waiting();
}
bool g_restoring_field = false;
std::optional<Arrival> g_joined_arrival;
constexpr const char* kHeroSettings[] = {"pikachu", "oshawott", "snivy", "tepig"};
uint64_t g_map_step = 0;
uint64_t g_choice_step = 0;
uint64_t g_frame_step = 0;
uint64_t g_file_list_step = ~0ull >> 1;
uint64_t g_file_list_from = 0;

bool g_lobby_to_park = false;
bool g_lobby_back_ended = false;
bool g_park_after_lobby = false;
bool g_in_multi_next = false;
bool g_multi_to_title = false;
bool g_park_from_lobby = false;

uint8_t g_heroes_before_lobby = 1;
bool g_lobby_hero = false;

void open_sign_for_test() {
    const char* test = std::getenv("WP_LOBBY_TEST");
    static int opened = 0;
    if (!test || g_scene != kSceneTitle) {
        return;
    }
    const char* at = test;
    for (int i = 0; i < opened && at; i++) {
        at = std::strchr(at, ',');
        at = at ? at + 1 : nullptr;
    }
    if (!at) {
        return;
    }
    static const auto start = std::chrono::steady_clock::now();
    auto since = std::chrono::steady_clock::now() - start;
    if (since >= std::chrono::milliseconds(std::atoi(at)) && options::open_online_from_title(nullptr)) {
        opened++;
        input::set_injected_buttons(0);
        return;
    }
    if (since >= std::chrono::milliseconds(std::atoi(at)) && !coop_menu_active() && g_hud_step - g_file_list_step > 60) {
        input::set_injected_buttons(std::chrono::duration_cast<std::chrono::milliseconds>(since).count() % 2000 < 100 ? input::kButtonTwo : 0);
    }
}

void title_sign() {
    static bool shown = false;
    bool sign = g_scene == kSceneTitle && !coop_menu_active() && g_hud_step - g_file_list_step <= 4 && g_hud_step - g_file_list_from >= 8;
    options::set_title_screen(sign);
    if (sign) {
        hint::sign(ui::label("title.coop"), ui::label("title.coop_play"), gamepad::pad_last() ? control_names::pad_button(padmap::kBack, gamepad::shown_family()) : "");
    } else if (shown) {
        hint::clear_sign();
    }
    shown = sign;
}
std::chrono::steady_clock::time_point g_hud_drawn{};
bool g_skipping = false;
bool g_skipping_framed = false;

void label_bomb_button();

void read_test_request() {
    static bool done = false;
    static std::chrono::steady_clock::time_point first{};
    const char* setting = std::getenv("WP_ATTRACTION");
    if (done || !setting || !*setting) {
        return;
    }
    auto now = std::chrono::steady_clock::now();
    if (first == std::chrono::steady_clock::time_point{}) {
        first = now;
    }
    const char* comma = std::strchr(setting, ',');
    double wait = comma ? std::atof(comma + 1) : 0.0;
    if (std::chrono::duration<double>(now - first).count() >= wait) {
        done = true;
        g_test_request = std::atoi(setting);
    }
}

}

uint64_t g_challenge_over_step = 0;
constexpr uint64_t kChallengeOverSteps = 300;

void coop_challenge_step() {
    if (g_challenge_call == g_hud_step && g_challenge_streak != 0) {
        return;
    }
    if (g_challenge_over_step != 0 && g_hud_step - g_challenge_over_step <= kChallengeOverSteps) {
        return;
    }
    g_challenge_streak = g_hud_step - g_challenge_call <= kChallengeGapSteps ? g_challenge_streak + 1 : 1;
    g_challenge_call = g_hud_step;
    if (g_challenge_streak < kChallengeSteadySteps) {
        return;
    }
    if (!in_challenge()) {
        g_challenge_started = true;
    }
    g_challenge_step = g_hud_step;
}

void battle_step(Cpu& c, HleFunction original) {
    coop_challenge_step();
    original(c);
}

void attraction_result(const std::string& name, uint32_t attraction, uint32_t score) {
    if (static_cast<int>(attraction) == g_result_attraction) {
        add_result(name, score);
    }
}

bool coop_going_to_park() {
    return g_scene == kSceneLobby && !g_online_attraction && coop_lobby_players() > 0 && coop_lobby_leaving();
}

bool coop_in_scene() {
    return g_in_story || g_held_for == presence::kWaitingScene;
}

bool coop_skip_ready(bool wanted, bool skipping) {
    static bool published = false;
    static bool noted = false;
    bool flag = wanted || skipping;
    if (flag != published) {
        published = flag;
        online::set_skip(flag);
        if (wanted) {
            log::write("online", "wants to skip the scene");
        }
    }
    std::vector<uint32_t> away;
    if (wanted && coop_on() && !g_alone) {
        uint32_t zone = disc::current_field();
        for (const presence::Peer& peer : online::peers()) {
            if (zone != 0 && peer.zone == zone && !peer.pose.skip) {
                away.push_back(peer.id);
            }
        }
    }
    bool ready = wanted && away.empty();
    if (wanted && !ready) {
        noted = true;
        show_waiting(away);
    } else if (noted) {
        noted = false;
        clear_waiting();
    }
    if (ready && coop_on() && coop_players_here() > 1) {
        log::write("online", "everyone skips the scene");
    }
    return ready;
}

bool coop_waiting() {
    return g_exit_held || g_held_for != presence::kNotWaiting;
}

namespace {

constexpr uint32_t kWindowState = 0x0C;
constexpr uint32_t kWindowWriting = 2;
constexpr uint32_t kWindowWaiting = 3;
constexpr uint32_t kBubbleState = 0x0C;
constexpr uint32_t kBubbleConfirmed = 0x1A;
constexpr uint32_t kBubbleWritten = 3;
constexpr uint32_t kBubbleQuestion = 5;
constexpr uint32_t kBubbleQuiz = 9;
constexpr uint32_t kQuestionAnswer = 0x28;
constexpr uint32_t kQuizAnswer = 0x54;
constexpr uint32_t kQuizAnswers = 3;
constexpr uint32_t kInputDown = 0x4;

enum Talk : uint32_t { kTalkNone = 0, kTalkAsking = 1, kTalkSpeaking = 2 };
constexpr uint32_t kTalkMode = 3;

uint32_t g_dialogue_label = 0;
Talk g_talk_mode = kTalkNone;
uint32_t g_talk_id = 0;
uint32_t g_ask_target = 0;
std::array<float, 3> g_ask_place{};
uint64_t g_talk_since = 0;
uint32_t g_boxes_read = 0;
uint32_t g_answer = 0;
uint32_t g_box = 0;
bool g_box_pressed = false;
uint64_t g_box_step = 0;
bool g_talk_noted = false;
uint64_t g_dialogue_step = 0;
constexpr uint64_t kBoxSeenSteps = 2;
constexpr uint64_t kBoxGoneSteps = 30;
constexpr float kAskLeave = 6.0f;
constexpr uint64_t kTalkStartSteps = 600;
constexpr uint64_t kTalkGoneSteps = 240;
constexpr float kAskReach = 8.0f;
constexpr uint64_t kTalkSteps = 90;

uint32_t text_hash(const std::string& text) {
    uint32_t hash = 2166136261u;
    for (unsigned char letter : text) {
        hash = (hash ^ letter) * 16777619u;
    }
    return hash;
}

void set_talk(Talk mode, uint32_t id) {
    g_talk_mode = mode;
    g_talk_id = id & ~kTalkMode;
    g_boxes_read = 0;
    g_answer = 0;
    g_talk_since = g_hud_step;
    online::set_talk(mode == kTalkNone || g_alone ? 0 : g_talk_id | mode, 0);
}

void clear_talk_note() {
    if (g_talk_noted) {
        g_talk_noted = false;
        clear_waiting();
    }
}

template <typename Ready> bool everyone_here(Ready ready) {
    uint32_t zone = disc::current_field();
    std::vector<uint32_t> away;
    for (const presence::Peer& peer : online::peers()) {
        if (zone != 0 && peer.zone == zone && !ready(peer)) {
            away.push_back(peer.id);
        }
    }
    if (away.empty()) {
        clear_talk_note();
        return true;
    }
    g_talk_noted = true;
    show_waiting(away);
    return false;
}

bool same_talk(const presence::Peer& peer) {
    return (peer.pose.talk & kTalkMode) != kTalkNone && (peer.pose.talk & ~kTalkMode) == g_talk_id;
}

std::vector<uint32_t> g_challenged_together;

void note_challengers() {
    for (const presence::Peer& peer : online::peers()) {
        auto known = std::find(g_challenged_together.begin(), g_challenged_together.end(), peer.id);
        if (peer.pose.waiting != presence::kWaitingChallenge && known != g_challenged_together.end()) {
            g_challenged_together.erase(known);
        } else if (peer.pose.waiting == presence::kWaitingChallenge && in_challenge() && known == g_challenged_together.end()) {
            g_challenged_together.push_back(peer.id);
        }
    }
}

bool held_for_us(const presence::Peer& peer) {
    if (peer.pose.waiting == presence::kWaitingScene) {
        return !g_in_story;
    }
    return peer.pose.waiting == presence::kWaitingChallenge && !in_challenge() &&
           std::find(g_challenged_together.begin(), g_challenged_together.end(), peer.id) == g_challenged_together.end();
}

bool asks_here(const presence::Peer& peer) {
    if (held_for_us(peer)) {
        return true;
    }
    std::array<float, 3> here = hero_position();
    bool near = std::hypot(peer.position[0] - here[0], peer.position[1] - here[1], peer.position[2] - here[2]) < kAskReach;
    return near && (peer.pose.talk & kTalkMode) != kTalkSpeaking;
}

bool left_ask() {
    std::array<float, 3> here = hero_position();
    return std::hypot(here[0] - g_ask_place[0], here[2] - g_ask_place[2]) > kAskLeave;
}

void talk_frame() {
    if (g_alone) {
        if (coop_talking() || in_challenge() || scene_skipping()) {
            g_alone_step = g_hud_step;
        }
        if (g_hud_step - g_alone_step > kAloneGoneSteps || g_scene != kScenePark) {
            log::write("online", "done with the trainer");
            g_alone = false;
            set_talk(kTalkNone, 0);
            publish_waiting();
        }
    }
    if (g_talk_mode == kTalkAsking && (!coop_on() || g_scene != kScenePark || g_exit_taken || left_ask())) {
        log::write("online", "no longer asks to talk");
        set_talk(kTalkNone, 0);
        clear_talk_note();
    }
    if (g_box != 0 && g_hud_step - g_box_step > kBoxGoneSteps) {
        g_box = 0;
        clear_talk_note();
    }
    if (g_talk_mode == kTalkSpeaking && !step_running() && g_hud_step > g_dialogue_step + kTalkGoneSteps && (g_boxes_read != 0 || g_hud_step > g_talk_since + kTalkStartSteps)) {
        log::write("online", "the conversation is over, %u boxes read", g_boxes_read);
        set_talk(kTalkNone, 0);
    }
}

}

void coop_step_talk(uint32_t id) {
    set_talk(kTalkSpeaking, id);
}

bool coop_talk_holds() {
    return g_talk_mode != kTalkNone || coop_talking();
}

bool coop_talks_with(const presence::Peer& peer) {
    return g_talk_mode == kTalkSpeaking && same_talk(peer);
}

bool coop_alone() {
    return g_alone;
}

bool coop_talk_pressed(uint32_t target, uint32_t species, bool pressed) {
    if (!coop_on() || g_scene != kScenePark) {
        return pressed;
    }
    bool trainer = std::find(std::begin(kTrainers), std::end(kTrainers), species) != std::end(kTrainers);
    if (trainer && g_talk_mode != kTalkAsking) {
        if (pressed) {
            log::write("online", "talks alone to the trainer %08x", target);
            g_alone = true;
            g_alone_step = g_hud_step;
            set_talk(kTalkNone, 0);
        }
        return pressed;
    }
    if (pressed && g_alone) {
        g_alone = false;
        publish_waiting();
    }
    if (g_talk_mode == kTalkAsking && pressed && target != g_ask_target) {
        log::write("online", "no longer asks to talk");
        set_talk(kTalkNone, 0);
        clear_talk_note();
        return false;
    }
    if (g_talk_mode != kTalkAsking) {
        if (!pressed) {
            return false;
        }
        g_ask_target = target;
        g_ask_place = hero_position();
        set_talk(kTalkAsking, target * 2654435761u);
        log::write("online", "asks to talk to %08x", target);
    }
    if (target != g_ask_target || !everyone_here(asks_here)) {
        return false;
    }
    log::write("online", "everyone talks to %08x", target);
    set_talk(kTalkSpeaking, g_talk_id);
    return true;
}

bool g_called = false;
uint64_t g_called_since = 0;
constexpr uint64_t kCalledSteps = 45;

bool g_called_to_stay = false;

void called_frame(Cpu& c) {
    talk_frame();
    note_challengers();
    uint32_t data = save_data(c);
    uint32_t chapter = data ? rd16(data) : 0;
    g_called_to_stay = false;
    std::vector<uint32_t> away;
    bool called = false;
    if (coop_on() && g_scene == kScenePark && !g_in_story && !coop_talking()) {
        away.push_back(online::own_id());
        for (const presence::Peer& peer : online::peers()) {
            if (peer.zone == 0 || peer.zone != disc::current_field()) {
                continue;
            }
            called |= peer.pose.holds;
            if (!peer.pose.holds) {
                away.push_back(peer.id);
            }
            bool held = held_for_us(peer);
            bool asking = (peer.pose.talk & kTalkMode) == kTalkAsking;
            g_called_to_stay = g_called_to_stay || held || ((asking || peer.pose.holds) && peer.pose.story <= chapter);
        }
    }
    g_called_since = called ? g_called_since + 1 : 0;
    if (g_called_since > kCalledSteps && !online::holds()) {
        show_players(away);
        g_called = true;
    } else if (g_called) {
        g_called = false;
        if (!online::holds()) {
            clear_waiting();
        }
    }
}

bool coop_talking() {
    return g_dialogue_step != 0 && g_hud_step - g_dialogue_step <= kTalkSteps;
}

void coop_dialogue_label(const std::string& label) {
    if (label.rfind("NAME_", 0) == 0 || label.rfind("TITLE_", 0) == 0) {
        return;
    }
    g_dialogue_label = text_hash(label);
}

namespace {

constexpr int kAnswerBias = 2;

uint32_t answer_code(uint32_t box, int answer) {
    return box << 4 | static_cast<uint32_t>(answer + kAnswerBias);
}

void share_answer(Cpu& c, uint32_t bubble, uint32_t state) {
    std::vector<Vote> votes = {{coop_place(online::own_id()), static_cast<int>(g_answer & 0xf) - kAnswerBias}};
    for (const presence::Peer& peer : online::peers()) {
        if (peer.zone == disc::current_field() && same_talk(peer) && peer.pose.answer >> 4 == g_boxes_read) {
            votes.push_back({coop_place(peer.id), static_cast<int>(peer.pose.answer & 0xf) - kAnswerBias});
        }
    }
    int answer = vote_result(votes);
    log::write("online", "question %u: own answer %d, %zu answers, everyone gets %d", g_boxes_read, votes[0].answer, votes.size(), answer);
    Cpu kept = c;
    constexpr uint32_t kFrame = 0x40;
    c.r[1] -= kFrame;
    wr32(c.r[1], kept.r[1]);
    if (state == kBubbleQuestion && answer >= -1 && answer <= 1) {
        c.r[3] = bubble;
        c.r[4] = static_cast<uint32_t>(answer);
        c.r[5] = 0;
        call(c, kSelectAnswer);
    }
    for (uint32_t i = 0; state == kBubbleQuiz && i < kQuizAnswers && rd32(bubble + kQuizAnswer) != static_cast<uint32_t>(answer); i++) {
        c.r[3] = bubble;
        c.r[4] = 0;
        c.r[5] = 0;
        c.r[6] = kInputDown;
        call(c, kWindowInput);
    }
    c = kept;
}

void box_step(Cpu& c, uint32_t bubble) {
    uint32_t state = rd32(bubble + kBubbleState);
    bool question = state == kBubbleQuestion || state == kBubbleQuiz;
    bool written = state == kBubbleWritten || question;
    if (written) {
        if (g_talk_mode != kTalkSpeaking) {
            set_talk(kTalkSpeaking, g_dialogue_label);
        }
        g_dialogue_step = g_hud_step;
    }
    bool other = g_box != 0 && bubble != g_box && g_hud_step - g_box_step <= kBoxSeenSteps;
    if (other || (!written && bubble != g_box)) {
        return;
    }
    if (bubble != g_box) {
        g_box = bubble;
        g_box_pressed = false;
    }
    g_box_step = g_hud_step;
    uint32_t flag = bubble + kBubbleConfirmed;
    if (!g_box_pressed && (!written || (rd8(flag) & 1) != 0)) {
        g_box_pressed = true;
        g_boxes_read++;
        log::write("online", "box %u read", g_boxes_read);
        if (question) {
            g_answer = answer_code(g_boxes_read, static_cast<int>(rd32(bubble + (state == kBubbleQuiz ? kQuizAnswer : kQuestionAnswer))));
        }
        online::set_talk(g_alone ? 0 : g_talk_id | g_talk_mode, g_alone ? 0 : g_boxes_read, g_alone ? 0 : g_answer);
    }
    if (!written) {
        g_box = 0;
        clear_talk_note();
        return;
    }
    if (!g_box_pressed || !coop_on() || g_alone || g_scene != kScenePark) {
        return;
    }
    bool ready = scene_skipping() || everyone_here([](const presence::Peer& peer) { return !same_talk(peer) || peer.pose.boxes_read >= g_boxes_read; });
    if (ready && question) {
        share_answer(c, bubble, state);
    }
    wr8(flag, static_cast<uint8_t>(ready ? rd8(flag) | 1 : rd8(flag) & ~1));
}

}

void coop_message_window(uint32_t window) {
    uint32_t state = rd32(window + kWindowState);
    if (state == kWindowWriting || state == kWindowWaiting) {
        g_dialogue_step = g_hud_step;
    }
}

void message_bubble_step(Cpu& c, HleFunction original) {
    box_step(c, c.r[3]);
    original(c);
}

void pick_scene(Cpu& c, HleFunction original) {
    int scene = static_cast<int>(c.r[3]);
    bool together = g_online_attraction;
    static int picked_scene = -1;
    static uint64_t picked_step = 0;
    if (scene == picked_scene && g_hud_step == picked_step) {
        log::write("game", "scene %d asked twice in one step, the second is dropped", scene);
        c.r[3] = 1;
        return;
    }
    picked_scene = scene;
    picked_step = g_hud_step;
    if (g_lobby_to_park && scene == kSceneAttraction && g_in_multi_next) {
        g_lobby_to_park = false;
        g_park_after_lobby = true;
        g_park_from_lobby = true;
        scene = kScenePark;
        g_lobby_hero = true;
        coop_lobby_done();
        Cpu kept = c;
        call(c, kSceneManagerGet);
        wr32(c.r[3] + kLobbyParameters + kParameterCount, 0);
        call(c, kGlobalManagerGet);
        uint32_t global = c.r[3];
        uint32_t data = rd32(global + kSaveData);
        wr8(data + kSaveHeroes, g_heroes_before_lobby);
        call(c, kOsGetTime);
        wr32(global + kArrivalTime, c.r[3]);
        wr32(global + kArrivalTime + 4, c.r[4]);
        wr8(global + kArrivalFieldHigh, rd8(data + kSaveField));
        wr8(global + kArrivalFieldLow, rd8(data + kSaveField + 1));
        wr16(global + kArrivalPoint, rd16(data + kSavePoint));
        wr8(global + kArrivalKind, rd8(data + kSaveArrivalKind));
        c = kept;
        c.r[3] = kScenePark;
        for (uint32_t i = 1; i < 4; i++) {
            wr8(c.r[13] - kRemoteConnected + i, 0);
        }
    }
    if (scene == kSceneTitle && g_scene == kSceneLobby && coop_lobby_players() > 0 && !g_online_attraction) {
        g_lobby_to_park = false;
        g_lobby_back_ended = false;
        Cpu kept = c;
        if (uint32_t data = save_data(c)) {
            wr8(data + kSaveHeroes, g_heroes_before_lobby);
        }
        c = kept;
        for (uint32_t i = 1; i < 4; i++) {
            wr8(c.r[13] - kRemoteConnected + i, 0);
        }
        coop_lobby_left();
    }
    if (g_online_attraction && scene == kSceneTitle) {
        scene = kScenePark;
        c.r[3] = kScenePark;
    }
    if (g_online_attraction && scene == kScenePark) {
        g_online_attraction = false;
        coop_lobby_done();
        for (uint32_t i = 1; i < 4; i++) {
            wr8(c.r[13] - kRemoteConnected + i, 0);
        }
        log::write("coop", "back in the park after the attraction played together");
    }
    if (g_choosing_hero && scene == kSceneAttraction) {
        g_choosing_hero = false;
        scene = kScenePark;
        g_restoring_field = true;
        c.r[3] = kScenePark;
        if (uint32_t data = save_data(c)) {
            wr8(data + kSaveHeroes, g_heroes_before_choice);
        }
        log::write("online", "hero chosen, back to the park");
    }
    if (scene != g_scene) {
        log::write("game", "scene %d", scene);
        if (scene == kSceneAttraction) {
            g_attraction_score = -1;
            g_live_score = -1;
            g_result_attraction = g_attraction;
            g_results.clear();
        } else if (g_scene == kSceneAttraction && g_attraction_score >= 0 && !together) {
            g_result_due = true;
            log::write("game", "attraction score %lld", static_cast<long long>(g_attraction_score));
        }
    }
    g_scene = scene;
    update_mode();
    original(c);
}

bool multi_goes_to_title(Cpu& c) {
    constexpr uint32_t kResultList = 0xac;
    Cpu kept = c;
    uint32_t out = c.r[1] - 0x40;
    wr32(out, 1);
    c.r[1] -= 0x80;
    call(c, kSceneManagerGet);
    c.r[4] = c.r[3] + kResultList;
    c.r[3] = out;
    c.r[5] = kChallengeName;
    call(c, kFindSceneParameter);
    bool title = c.r[3] != 0 && rd32(out) == 0;
    c = kept;
    return title;
}

void sequencer_multi_next(Cpu& c, HleFunction original) {
    g_park_after_lobby = false;
    g_multi_to_title = multi_goes_to_title(c);
    g_in_multi_next = true;
    original(c);
    g_in_multi_next = false;
    if (g_park_after_lobby) {
        g_park_after_lobby = false;
        c.r[3] = kSequencerSingle;
        log::write("coop", "the Pokémon choice goes on like the title's single player start");
    }
}

void end_scene(Cpu& c, HleFunction original) {
    bool exit = (g_exit_asked && c.lr == kExitEndSceneReturn) || g_attraction_asked;
    if (exit) {
        g_exit_to_attraction = g_attraction_asked;
    }
    g_exit_asked = false;
    g_attraction_asked = false;
    if (exit && coop_on()) {
        g_exit_taken = true;
        g_exit_loaded = false;
        publish_waiting();
    }
    if (exit && coop_on() && g_exit_to_attraction && exit_waiting_for(keep_publishing(), exit_kind()) == 0) {
        if (coop_attraction_seats(players_at_attraction()) > 1) {
            log::write("online", "everyone is at the attraction");
            Cpu kept = c;
            send_together(c);
            c = kept;
        } else {
            go_in_alone();
        }
    }
    if (exit && coop_on() && exit_waiting_for(keep_publishing(), exit_kind()) > 0) {
        g_exit_held = true;
        log::write("online", g_exit_to_attraction ? "waiting for the other players at the attraction" : "waiting for the other players at the zone exit");
        return;
    }
    if (exit && coop_on() && !g_exit_to_attraction) {
        leave_by_exit();
    }
    original(c);
}

void field_data_load(Cpu& c, HleFunction original) {
    if (g_restoring_field) {
        g_restoring_field = false;
        c.r[4] = g_field_before_choice >> 8;
        c.r[5] = g_field_before_choice & 0xff;
        wr16(save_data(c) + kSaveField, static_cast<uint16_t>(g_field_before_choice));
        if (g_joined_arrival) {
            wr16(save_data(c) + kSavePoint, g_joined_arrival->point);
            wr8(save_data(c) + kSaveArrivalKind, g_joined_arrival->kind);
        }
    }
    g_joined_arrival.reset();
    g_exit_loaded = g_exit_taken;
    if (g_park_from_lobby) {
        g_park_from_lobby = false;
        Cpu kept = c;
        call(c, kSceneManagerGet);
        wr32(c.r[3] + kPreviousScene, kSceneTitle);
        c = kept;
    }
    Cpu kept = c;
    coop_before_field_load(c);
    force_hero(c);
    c = kept;
    original(c);
}

void add_scene_parameter(Cpu& c, HleFunction original) {
    uint32_t lobby_players = coop_lobby_players();
    if (lobby_players > 0 && !g_online_attraction && g_in_multi_next && g_multi_to_title && (guest_text_is(c.r[4], "FromMulti") || guest_text_is(c.r[4], "AttractionId") || guest_text_is(c.r[4], "PlayerNum"))) {
        return;
    }
    if (g_online_attraction && g_scene == kScenePark && guest_text_is(c.r[4], "PokemonId")) {
        c.r[4] = kPlayerNumName;
        c.r[5] = lobby_players;
    }
    if (lobby_players > 0 && g_scene == kSceneTitle && guest_text_is(c.r[4], "Single")) {
        uint32_t r3 = c.r[3];
        uint32_t r5 = c.r[5];
        input::set_seats(coop_lobby_seat(), kKeptRemotes);
        if (uint32_t data = save_data(c)) {
            g_heroes_before_lobby = rd8(data + kSaveHeroes);
            wr8(data + kSaveHeroes, kAllHeroes);
        }
        connect_remotes(c, lobby_players);
        c.r[3] = r3;
        c.r[4] = kMultiName;
        c.r[5] = r5;
        log::write("game", "the title goes to the Pokémon choice for %u players", lobby_players);
        original(c);
        c.r[3] = r3;
        c.r[4] = kPlayerNumName;
        c.r[5] = lobby_players;
    }
    if (guest_text_is(c.r[4], "ChangeField")) {
        g_exit_asked = true;
    }
    if ((g_choosing_hero || coop_lobby_players() > 0) && guest_text_is(c.r[4], "ExplanationSkip")) {
        c.r[5] = 1;
    }
    if (coop_lobby_players() > 0 && !g_online_attraction && g_scene == kSceneLobby && guest_text_is(c.r[4], "PlayerId")) {
        uint32_t hero = (c.r[5] >> (8 * coop_lobby_seat())) & 0xff;
        if (hero < std::size(kHeroSettings)) {
            settings::store("online.hero", kHeroSettings[hero]);
            log::write("online", "chose %s in the Pokémon choice", kHeroSettings[hero]);
        }
        g_lobby_to_park = !std::getenv("WP_ONLINE_ATTRACTION");
    }
    if (coop_lobby_players() > 0 && !g_online_attraction && !std::getenv("WP_ONLINE_ATTRACTION") && g_scene == kSceneLobby) {
        Cpu kept = c;
        call(c, kSceneManagerGet);
        uint32_t next = c.r[3] + kNextSceneParameters;
        c = kept;
        if (c.r[3] == next) {
            if (guest_text_is(c.r[4], "Challenge")) {
                original(c);
            } else if (guest_text_is(c.r[4], "AttractionId")) {
                c.r[4] = kSingleName;
                c.r[5] = 0;
                original(c);
            }
            return;
        }
    }
    if (g_choosing_hero && g_scene == kSceneLobby && guest_text_is(c.r[4], "PlayerId") && c.r[5] < std::size(kHeroSettings)) {
        settings::store("online.hero", kHeroSettings[c.r[5]]);
        log::write("online", "chose %s in the lobby", kHeroSettings[c.r[5]]);
    }
    if (const char* online = std::getenv("WP_ONLINE_ATTRACTION"); online && std::atoi(online) > 0 && guest_text_is(c.r[4], "AttractionId")) {
        c.r[5] = static_cast<uint32_t>(std::min(std::atoi(online), 4) - 1);
    }
    if (guest_text_is(c.r[4], "AttractionId")) {
        int attraction = static_cast<int>(c.r[5]);
        g_attraction = attraction;
        g_attraction_asked = g_scene == kScenePark && !g_choosing_hero;
        log::write("game", "attraction %d (%s)", attraction, attraction >= 0 && attraction < 4 ? kAttractionNames[attraction] : "unknown");
        update_mode();
    }
    original(c);
}

bool in_park() {
    return g_scene == kScenePark;
}

const char* challenge_layout(uint32_t name) {
    static constexpr const char* kMarks[] = {"rMnFdStart", "rMnFdTime00", "rMnFdTime01", "oMnFdWin", "oMnFdLose", "oMnFdEnd"};
    for (const char* mark : kMarks) {
        if (guest_text_is(name, mark + 1)) {
            return mark;
        }
    }
    return nullptr;
}

void music_play(Cpu& c, HleFunction original) {
    constexpr uint32_t kAttractionMenuMusic = 10;
    constexpr uint32_t kColosseumMenuMusic = 15;
    if (c.r[4] == kAttractionMenuMusic && !g_online_attraction && coop_lobby_players() > 0) {
        c.r[4] = kColosseumMenuMusic;
    }
    c.r[4] = coop_menu_sound(c.r[4]);
    original(c);
}

bool hud_away() {
    constexpr auto kLoadingAfter = std::chrono::milliseconds(250);
    return std::chrono::steady_clock::now() - g_hud_drawn > kLoadingAfter;
}

void layout_draw(Cpu& c, HleFunction original) {
    constexpr uint32_t kLayoutName = 0x0C;
    constexpr uint32_t kLayoutShown = 0x2C;
    bool hud = c.lr == kHudLayoutReturn;
    constexpr uint32_t kLayoutState = 0x35D;
    constexpr uint8_t kLayoutOnScreen = 0x04;
    constexpr uint8_t kLayoutMovingDown = 0x09;
    uint8_t list_state = rd8(c.r[3] + kLayoutState);
    bool list_open = (list_state & kLayoutOnScreen) != 0 || list_state == kLayoutMovingDown;
    if (g_scene == kSceneTitle && rd8(c.r[3] + kLayoutShown) != 0 && list_open && guest_text_is(c.r[3] + kLayoutName, "MnStStartSave")) {
        if (g_hud_step - g_file_list_step > 4) {
            g_file_list_from = g_hud_step;
        }
        g_file_list_step = g_hud_step;
    }
    if (g_scene == kSceneTitle || g_scene == kSceneLobby) {
        coop_menu_layout(c);
    }
    static bool adventure_lobby = false;
    if (g_scene == kSceneLobby) {
        adventure_lobby = !g_online_attraction && coop_lobby_players() > 0;
    }
    if (adventure_lobby && (guest_text_is(c.r[3] + kLayoutName, "MnAmCharaEffect") || (guest_text_is(c.r[3] + kLayoutName, "MnAmBg") && !coop_lobby_backdrop(c.r[3])))) {
        return;
    }
    bool minimap = hud && guest_text_is(c.r[3] + kLayoutName, "MnFdMap");
    if (hud) {
        g_hud_drawn = std::chrono::steady_clock::now();
    }
    if (hud && rd8(c.r[3] + kLayoutShown) != 0) {
        if (minimap) {
            g_map_step = g_hud_step;
        } else if (guest_text_is(c.r[3] + kLayoutName, "MnEvFrame")) {
            g_frame_step = g_hud_step;
        } else if (const char* mark = challenge_layout(c.r[3] + kLayoutName)) {
            static uint64_t last_shown[2] = {};
            bool over = mark[0] == 'o';
            if (g_hud_step - last_shown[over] > 1) {
                log::write("game", "challenge layout %s shown", mark + 1);
            }
            last_shown[over] = g_hud_step;
            if (over) {
                g_challenge_over_step = g_hud_step;
                g_challenge_step = 0;
                g_challenge_streak = 0;
            } else {
                coop_challenge_step();
            }
        } else if (guest_text_is(c.r[3] + kLayoutName, "MnFdYesNoButton") || guest_text_is(c.r[3] + kLayoutName, "MnFdList") ||
                   guest_text_is(c.r[3] + kLayoutName, "MnFdListQuiz") || guest_text_is(c.r[3] + kLayoutName, "MnFdBattleWindow")) {
            g_choice_step = g_hud_step;
        }
    }
    if (hud && photo_mode::on()) {
        return;
    }
    if (minimap) {
        gx::mark_right_anchor(true);
    }
    original(c);
    if (minimap) {
        gx::mark_right_anchor(false);
    }
}

namespace {

constexpr uint32_t kInputDelay = 6;
constexpr int64_t kLoadingPolls = 60;
constexpr std::chrono::seconds kLoadingPatience{30};
constexpr std::chrono::seconds kInputPatience{10};
constexpr uint32_t kQueuedPolls = 0x26fc;
constexpr uint32_t kPollRemotes = 0x8;
constexpr uint32_t kPollRemoteBytes = 0x130;
constexpr uint32_t kPollSwings = 0xf0;
constexpr uint32_t kPollCount = 0x12c;
constexpr uint32_t kSampleSwing = 0xc;
constexpr uint8_t kIdleSample[0xf0] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xbf, 0x80, 0, 0, 0, 0, 0, 0, 0x3f, 0x80, 0, 0, 0, 0, 0, 0,
    0x3e, 0x9d, 0xf4, 0x5d, 0xbe, 0x4c, 0x17, 0x46, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x3f, 0x80, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0x3f, 0xbd, 0xb2, 0x64, 0, 0, 0, 0, 0, 0, 0, 0, 0x3f, 0x80, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x02};
constexpr uint16_t kPointerValid = 0x8000;
constexpr uint16_t kChoiceReady = 0x4000;
constexpr float kPointerScale = 16384.0f;
constexpr uint32_t kSampleBytes = 0xf0;
constexpr uint32_t kSamplePointer = 0x20;
constexpr uint32_t kSampleVector = 0x28;
constexpr uint32_t kSampleSpeed = 0x30;
constexpr uint32_t kSampleValid = 0x5e;
bool g_lockstep = false;
bool g_lock_armed = false;
int64_t g_lock_frame = 0;
int64_t g_lock_poll = 0;
std::map<int64_t, presence::Input> g_own_inputs;
presence::Input g_own_last;
uint16_t g_own_pressed = 0;
std::array<uint32_t, 4> g_lock_previous{};
std::array<std::pair<float, float>, 4> g_lock_pointer{};
std::array<bool, 4> g_lock_gone{};
std::array<bool, 4> g_lock_ready{};
bool g_choice_ready = false;

float guest_float(uint32_t address) {
    return std::bit_cast<float>(rd32(address));
}

void put_float(uint32_t address, float value) {
    wr32(address, std::bit_cast<uint32_t>(value));
}

constexpr int64_t kLobbyFirstPoll = 0x40000000;
constexpr int64_t kLobbyQuietPolls = 90;
bool g_lock_lobby = false;

bool lobby_lockstep_wanted() {
    return g_scene == kSceneLobby && coop_lobby_players() > 1 && online::running();
}

bool lockstep_wanted() {
    return lobby_lockstep_wanted() || (g_scene == kSceneAttraction && coop_lobby_players() > 1 && (g_online_attraction || std::getenv("WP_ONLINE_ATTRACTION")));
}

void lockstep_frame(Cpu& c) {
    bool lobby = lobby_lockstep_wanted();
    if (g_scene != kSceneAttraction || lobby != g_lock_lobby) {
        g_lock_armed = lobby && lobby == g_lock_lobby && coop_lobby_leaving();
    }
    g_lock_lobby = lobby;
    bool on = lockstep_wanted() && g_lock_armed;
    if (on && !g_lockstep) {
        g_lockstep = true;
        g_lock_frame = 0;
        g_lock_poll = lobby ? kLobbyFirstPoll : 0;
        g_own_inputs.clear();
        g_own_last = {};
        g_own_pressed = 0;
        g_lock_previous = {};
        g_lock_pointer = {};
        g_lock_gone = {};
        g_lock_ready = {};
        online::set_input(0, {});
        log::write("coop", "%s in lockstep for %u players, input delay %u frames", lobby ? "Pokémon choice" : "attraction", coop_lobby_players(), kInputDelay);
    } else if (!on && g_lockstep) {
        g_lockstep = false;
        g_lock_previous = {};
        g_lock_pointer = {};
        log::write("coop", "lockstep over after %lld frames", static_cast<long long>(g_lock_frame));
    }
    if (!g_lockstep) {
        return;
    }
    g_lock_frame++;
    if (g_lock_frame % 600 == 0) {
        log::write("coop", "lockstep frame %lld rand %08x", static_cast<long long>(g_lock_frame), rd32(kRandState));
    }
}

void note_own_input(uint32_t buffer, uint32_t count) {
    if (count > 0) {
        presence::Input input;
        input.buttons = static_cast<uint16_t>(rd32(buffer) & ~kPointerValid);
        if (static_cast<int8_t>(rd8(buffer + kSampleValid)) > 0) {
            input.buttons |= kPointerValid;
            input.x = static_cast<int16_t>(std::clamp(guest_float(buffer + kSamplePointer) * kPointerScale, -32767.0f, 32767.0f));
            input.y = static_cast<int16_t>(std::clamp(guest_float(buffer + kSamplePointer + 4) * kPointerScale, -32767.0f, 32767.0f));
        }
        input.buttons &= static_cast<uint16_t>(g_lock_lobby ? ~(input::kButtonOne | input::kButtonB | kChoiceReady) : ~kChoiceReady);
        g_own_last = input;
        g_own_pressed |= input.buttons & static_cast<uint16_t>(~kPointerValid);
    }
}

void send_own_input() {
    int64_t target = g_lock_poll + kInputDelay;
    presence::Input input = g_own_last;
    input.buttons |= g_own_pressed;
    g_own_pressed = 0;
    if (g_choice_ready) {
        input.buttons |= kChoiceReady;
    }
    g_own_inputs[target] = input;
    g_own_inputs.erase(g_own_inputs.begin(), g_own_inputs.lower_bound(g_lock_poll - 2));
    online::set_input(static_cast<uint32_t>(target), input);
}

presence::Input lockstep_input(uint32_t seat, int64_t poll) {
    if (poll <= static_cast<int64_t>(kInputDelay) || (g_lock_lobby && poll <= kLobbyFirstPoll + kLobbyQuietPolls)) {
        return {};
    }
    if (seat == coop_lobby_seat()) {
        auto found = g_own_inputs.find(poll);
        return found == g_own_inputs.end() ? presence::Input{} : found->second;
    }
    if (g_lock_gone[seat]) {
        return g_lock_lobby ? coop_lobby_stand_in(seat, poll) : presence::Input{};
    }
    presence::Input input;
    auto start = std::chrono::steady_clock::now();
    auto patience = poll - (g_lock_lobby ? kLobbyFirstPoll + kLobbyQuietPolls : 0) < kLoadingPolls ? kLoadingPatience : kInputPatience;
    struct Frozen {
        bool on = false;
        ~Frozen() {
            if (on) {
                freeze_time(false);
            }
        }
    } frozen;
    while (!online::peer_input(coop_lobby_seat_id(seat), static_cast<uint32_t>(poll), input)) {
        if (!frozen.on) {
            frozen.on = true;
            freeze_time(true);
        }
        const std::vector<presence::Peer>& peers = online::peers();
        bool left = std::none_of(peers.begin(), peers.end(), [&](const presence::Peer& peer) { return peer.id == coop_lobby_seat_id(seat); });
        if (left || std::chrono::steady_clock::now() - start > patience) {
            log::write("coop", left ? "player %u left, playing on without" : "player %u sent nothing for %lld s, playing on without", seat + 1, static_cast<long long>(patience.count()));
            g_lock_gone[seat] = true;
            return {};
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    if (waited > 50) {
        log::write("coop", "waited %lld ms for player %u at read %lld", static_cast<long long>(waited), seat + 1, static_cast<long long>(poll));
    }
    return input;
}

void write_sample(uint32_t buffer, uint32_t seat, const presence::Input& input) {
    uint32_t held = input.buttons & ~kPointerValid;
    uint32_t previous = g_lock_previous[seat];
    g_lock_previous[seat] = held;
    for (uint32_t i = 0; i < kSampleBytes; i++) {
        wr8(buffer + i, kIdleSample[i]);
    }
    wr32(buffer, held);
    wr32(buffer + 4, held & ~previous);
    wr32(buffer + 8, previous & ~held);
    auto& [px, py] = g_lock_pointer[seat];
    float x = px;
    float y = py;
    if (input.buttons & kPointerValid) {
        x = static_cast<float>(input.x) / kPointerScale;
        y = static_cast<float>(input.y) / kPointerScale;
    }
    float vx = x - px;
    float vy = y - py;
    put_float(buffer + kSamplePointer, x);
    put_float(buffer + kSamplePointer + 4, y);
    put_float(buffer + kSampleVector, vx);
    put_float(buffer + kSampleVector + 4, vy);
    put_float(buffer + kSampleSpeed, std::sqrt(vx * vx + vy * vy));
    wr8(buffer + kSampleValid, (input.buttons & kPointerValid) ? 2 : 0);
    px = x;
    py = y;
}

}

void rand_hook(Cpu& c, HleFunction original) {
    if (c.lr != kSceneSetupRand && !g_lock_armed && !lobby_lockstep_wanted() && lockstep_wanted()) {
        g_lock_armed = true;
        wr32(kRandState, coop_lobby_seat_id(0) | 1);
    }
    original(c);
}

void kpad_read(Cpu& c, HleFunction original) {
    if (!lockstep_wanted() || c.r[3] >= coop_lobby_players()) {
        original(c);
        return;
    }
    uint32_t channel = c.r[3];
    uint32_t buffer = c.r[4];
    original(c);
    if (g_lockstep && channel == coop_lobby_seat()) {
        note_own_input(buffer, c.r[3]);
    }
    for (uint32_t i = 0; i < kSampleBytes; i++) {
        wr8(buffer + i, kIdleSample[i]);
    }
    c.r[3] = 1;
}

void lockstep_input_step(Cpu& c) {
    constexpr uint32_t kLoopPlaying = 3;
    if (!g_lockstep || !lockstep_wanted() || rd32(kLoopMode) != kLoopPlaying) {
        return;
    }
    Cpu kept = c;
    call(c, kInputManager);
    uint32_t poll = rd32(c.r[3] + kQueuedPolls);
    c = kept;
    if (poll == 0) {
        return;
    }
    g_lock_poll++;
    send_own_input();
    g_choice_ready = false;
    std::array<presence::Input, 4> inputs{};
    bool ready = true;
    for (uint32_t seat = 0; seat < coop_lobby_players(); seat++) {
        inputs[seat] = lockstep_input(seat, g_lock_poll);
        g_lock_ready[seat] |= (inputs[seat].buttons & kChoiceReady) != 0;
        inputs[seat].buttons &= static_cast<uint16_t>(~kChoiceReady);
        ready &= g_lock_ready[seat] || g_lock_gone[seat];
    }
    for (uint32_t seat = 0; seat < coop_lobby_players(); seat++) {
        uint32_t remote = poll + kPollRemotes + seat * kPollRemoteBytes;
        write_sample(remote, seat, g_lock_lobby && !ready ? presence::Input{} : inputs[seat]);
        for (uint32_t i = 0; i < 12; i += 4) {
            wr32(remote + kPollSwings + i, rd32(remote + kSampleSwing + i));
        }
        wr32(remote + kPollCount, 1);
    }
}

void pokemon_choice_input(Cpu& c, HleFunction original) {
    constexpr uint32_t kChoiceState = 0x4;
    constexpr uint32_t kChoiceOpen = 3;
    g_choice_ready = rd16(c.r[3] + kChoiceState) == kChoiceOpen;
    original(c);
}

void loop_phase_run(Cpu& c, HleFunction original) {
    constexpr uint32_t kStepPhase = 2;
    constexpr uint32_t kFirstHeldPhase = 4;
    constexpr uint32_t kLastHeldPhase = 9;
    uint32_t phase = rd32(kLoopPhase);
    if (phase == kStepPhase && c.lr >= kLoopBegin && c.lr < kLoopEnd) {
        lockstep_input_step(c);
    }
    if (g_held_for != presence::kNotWaiting && c.lr >= kLoopBegin && c.lr < kLoopEnd && phase >= kFirstHeldPhase && phase <= kLastHeldPhase) {
        return;
    }
    original(c);
}

void scene_manager_run_begin(Cpu& c, HleFunction original) {
    lockstep_frame(c);
    puppets_scene_change(c);
    if (g_held_for != presence::kNotWaiting) {
        std::vector<uint32_t> away = coop_on() ? scene_waits_for(c, g_held_for) : std::vector<uint32_t>();
        bool scene = g_held_for == presence::kWaitingScene;
        bool seen_before = g_held_on_arrival && std::chrono::steady_clock::now() - g_held_since > kArrivalPatience;
        if (!away.empty() && !seen_before) {
            show_waiting(away);
            return;
        }
        g_held_for = presence::kNotWaiting;
        clear_waiting();
        log::write("online", !away.empty() ? "the others saw this arrival before" : scene ? "everyone is in the story scene" : "everyone is in the challenge");
    }
    original(c);
    update_prompts();
    called_frame(c);
    constexpr uint64_t kSceneHiddenSteps = 60;
    constexpr uint64_t kShownSteps = 4;
    constexpr uint64_t kFrameGoneSteps = 10;
    g_hud_step++;
    bool park = g_scene == kScenePark;
    bool map_shown = g_hud_step - g_map_step <= kShownSteps;
    bool choice_shown = g_hud_step - g_choice_step <= kShownSteps;
    bool framed = g_frame_step != 0 && g_hud_step - g_frame_step <= kShownSteps;
    bool frame_gone = g_frame_step == 0 || g_hud_step - g_frame_step > kFrameGoneSteps;
    bool loading = hud_away();
    if (!g_skipping) {
        g_skipping_framed = framed;
    }
    bool scene = park && !loading && !choice_shown && (framed || g_hud_step - g_map_step > kSceneHiddenSteps);
    bool over = !park || loading || choice_shown || (g_skipping_framed ? frame_gone : map_shown);
    static const auto started = std::chrono::steady_clock::now();
    static double fake_from = -1, fake_to = -1;
    static const bool fake = std::getenv("WP_FAKE_STORY") && std::sscanf(std::getenv("WP_FAKE_STORY"), "%lf,%lf", &fake_from, &fake_to) == 2;
    double since = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    bool faked = fake && since >= fake_from && since < fake_to;
    g_skipping = skip_scene(c, scene || faked, over && !faked, g_scene == kSceneTitle);
    bool in_story = (scene || faked) && coop_on() && !g_alone;
    if (in_story != g_in_story) {
        g_in_story = in_story;
        publish_waiting();
        if (!in_story) {
            g_story_end_step = g_hud_step;
        } else if (!step_just_shared() && !g_exit_taken && g_hud_step - g_story_end_step > kStoryApartSteps && !scene_waits_for(c, presence::kWaitingScene).empty()) {
            hold_for(presence::kWaitingScene);
            log::write("online", "waiting for the other players to start the story scene");
        }
    }
    static double fake_challenge_from = -1, fake_challenge_to = -1;
    static const bool fake_challenge = std::getenv("WP_FAKE_CHALLENGE") && std::sscanf(std::getenv("WP_FAKE_CHALLENGE"), "%lf,%lf", &fake_challenge_from, &fake_challenge_to) == 2;
    if (fake_challenge && since >= fake_challenge_from && since < fake_challenge_to) {
        coop_challenge_step();
    }
    static bool was_in_challenge = false;
    if (in_challenge() != was_in_challenge) {
        was_in_challenge = !was_in_challenge;
        publish_waiting();
    }
    if (g_challenge_started) {
        g_challenge_started = false;
        log::write("online", "a challenge starts");
        if (coop_on() && !g_alone && !step_just_shared() && !g_exit_taken && !g_in_story && !scene_waits_for(c, presence::kWaitingChallenge).empty()) {
            hold_for(presence::kWaitingChallenge);
            log::write("online", "waiting for the other players to start the challenge");
        }
    }
    if (g_exit_loaded && loading) {
        g_exit_arrived = true;
    }
    if (g_exit_taken && g_exit_arrived && park && map_shown && !loading) {
        g_exit_taken = false;
        g_attraction_alone = false;
        g_exit_loaded = false;
        g_exit_arrived = false;
        publish_waiting();
    }
    if (coop_challenge_won(c, park && in_challenge() && !g_alone && !g_exit_held && !g_in_story && !g_restoring_field)) {
        uint32_t zone = disc::current_field();
        log::write("online", "another player won the challenge, reloading zone %04u", zone);
        g_field_before_choice = (zone / 100) << 8 | (zone % 100);
        g_restoring_field = true;
        g_challenge_step = 0;
        call(c, kSceneManagerGet);
        call(c, kEndScene);
    }
    static auto next_join = std::chrono::steady_clock::now();
    if (park && !g_exit_held && !g_exit_taken && !g_in_story && !g_called_to_stay && !coop_talking() && !step_waiting() && g_held_for == presence::kNotWaiting && !in_challenge() && !g_choosing_hero && !g_restoring_field && std::chrono::steady_clock::now() >= next_join) {
        next_join = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        Arrival arrival;
        if (uint32_t zone = coop_zone_to_join(c, arrival)) {
            g_joined_arrival = arrival;
            log::write("online", "going to zone %04u where the other players are", zone);
            g_field_before_choice = (zone / 100) << 8 | (zone % 100);
            g_restoring_field = true;
            call(c, kSceneManagerGet);
            call(c, kEndScene);
        }
    }
    if (g_exit_held) {
        std::vector<uint32_t> away;
        int missing = coop_on() ? exit_waiting_for(keep_publishing(), exit_kind(), kExitReach, &away) : 0;
        if (missing == 0) {
            release_exit();
            log::write("online", g_exit_to_attraction ? "everyone is at the attraction" : "everyone is at the zone exit");
            if (g_exit_to_attraction && coop_attraction_seats(players_at_attraction()) > 1) {
                send_together(c);
            } else if (g_exit_to_attraction && g_attraction >= 0) {
                go_in_alone();
                add_scene_parameter_to(c, kLobbyParameters, kLobbyAttractionName, static_cast<uint32_t>(g_attraction));
                add_scene_parameter_to(c, kLobbyParameters, kLobbySkipName, 0);
                add_scene_parameter_to(c, kLobbyParameters, kLobbyHeroName, 0);
                g_attraction_asked = false;
            } else if (!g_exit_to_attraction) {
                leave_by_exit();
            }
            call(c, kSceneManagerGet);
            call(c, kEndScene);
        } else {
            show_waiting(away);
        }
    }
    coop_frame(c, park && !g_choosing_hero && !g_restoring_field);
    bool settled = park && !loading && !g_restoring_field && !g_exit_held && !scene_changing();
    coop_steps_frame(c, settled);
    coop_world_frame(c, settled);
    if (g_scene == kSceneTitle) {
        nand::set_coop_saves(online::synced() || coop_menu_active());
    }
    coop_menu_frame(g_scene == kSceneTitle);
    rush_menus(c, coop_menu_rushing());
    if (g_scene == kSceneLobby) {
        coop_lobby_frame(!g_online_attraction);
        if (coop_lobby_back() && !g_lobby_back_ended && !g_online_attraction) {
            g_lobby_back_ended = true;
            Cpu kept = c;
            add_scene_parameter_to(c, kNextSceneParameters, kChallengeName, 0);
            call(c, kSceneManagerGet);
            call(c, kEndScene);
            c = kept;
        }
    }
    open_sign_for_test();
    title_sign();
    send_result(park);
    live_scores();
    show_results();
    hide_results();
    modifiers_frame(c, park);
    achievements_frame(c, park, g_scene == kSceneTitle);
    if (attraction::mode() == attraction::Mode::Shake) {
        label_bomb_button();
    }
    if (g_scene != kScenePark) {
        return;
    }
    read_test_request();
    if (!coop_on()) {
        g_hero_chosen = false;
    } else if (!g_hero_chosen && !loading && map_shown && !g_lobby_hero && !std::getenv("WP_ONLINE_HERO") && save_data(c) && rd16(save_data(c) + kSaveField) != 0) {
        g_hero_chosen = true;
        g_choosing_hero = true;
        g_field_before_choice = rd16(save_data(c) + kSaveField);
        g_heroes_before_choice = rd8(save_data(c) + kSaveHeroes);
        wr8(save_data(c) + kSaveHeroes, kAllHeroes);
        g_test_request = 1;
    }
    int request = g_test_request;
    if (request < 1 || request > 4) {
        return;
    }
    g_test_request = 0;
    log::write("game", g_choosing_hero ? "choosing the online hero in the lobby" : "test: entering attraction %d", request);
    call(c, kSceneManagerGet);
    c.r[3] += kNextSceneParameters;
    const char* movie = std::getenv("WP_MOVIE");
    c.r[4] = movie ? kMovieName : kAttractionIdName;
    c.r[5] = movie ? static_cast<uint32_t>(std::atoi(movie)) : static_cast<uint32_t>(request - 1);
    call(c, kAddSceneParameter);
    call(c, kSceneManagerGet);
    call(c, kEndScene);
}

namespace {

constexpr uint32_t kDanceSlotTicks = 0x1f54;
constexpr uint32_t kChartCues = 0xbcc;
constexpr int kChartSlots = 151;
constexpr uint32_t kCueBeat = 0x1f;
constexpr uint32_t kCueHeld = 0;
constexpr uint32_t kCueNone = 0xff;
constexpr uint32_t kCuePose = 0x20;
constexpr uint32_t kDanceTickOffset = 0x5318;
constexpr uint32_t kDancePoseSwings = 0x5294;
constexpr uint32_t kDanceVerdicts = 0x52a4;
constexpr uint32_t kDanceGreatWindow = 0x1f34;
constexpr uint32_t kDancePoseWindow = 0x1f38;
constexpr uint32_t kSwingReports = 6;

struct DanceMove {
    uint32_t cue;
    int icon;
    uint32_t move;
};

constexpr DanceMove kMoves[] = {
    {0x10, 0, attraction::kMoveLeft}, {0x12, 2, attraction::kMoveUp},   {0x16, 1, attraction::kMoveDown}, {0x14, 7, attraction::kMoveRight},
    {0x13, 3, attraction::kMoveKick}, {0x20, 4, attraction::kMovePose}, {0x21, 5, attraction::kMovePose}, {0x22, 6, attraction::kMovePose},
};
constexpr int kMoveCount = static_cast<int>(sizeof kMoves / sizeof kMoves[0]);

struct DancePart {
    uint32_t tick;
    uint32_t chart;
};

constexpr DancePart kParts[2] = {{0x1f4c, 0x1f04}, {0x1f50, 0x1f08}};

std::atomic<uint32_t> g_dance{0};
std::atomic<uint32_t> g_dance_vtable{0};
std::atomic<int> g_dance_part{0};
std::atomic<int64_t> g_dance_seen{0};

int64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

struct Song {
    int32_t tick = 0;
    int32_t slot_ticks = 0;
    uint32_t cues = 0;
};

bool song(Song& current) {
    uint32_t dance = g_dance;
    if (!dance || now_ms() - g_dance_seen > 250 || rd32(dance) != g_dance_vtable) {
        return false;
    }
    const DancePart& part = kParts[g_dance_part];
    current.tick = static_cast<int32_t>(rd32(dance + part.tick));
    current.slot_ticks = static_cast<int32_t>(rd32(dance + kDanceSlotTicks));
    uint32_t chart = rd32(dance + part.chart);
    if (current.slot_ticks <= 0 || current.slot_ticks > 1000 || current.tick < -1000 || current.tick > 1000000 || chart < 0x80000000u) {
        return false;
    }
    current.cues = chart + kChartCues;
    return true;
}

int move_of(uint32_t cue) {
    for (int i = 0; i < kMoveCount; i++) {
        if (kMoves[i].cue == cue) {
            return i;
        }
    }
    return -1;
}

uint32_t cue_at(uint32_t cues, int slot) {
    return slot >= 0 && slot < kChartSlots ? rd32(cues + 4 * static_cast<uint32_t>(slot)) : kCueNone;
}

int move_at(uint32_t cues, int slot) {
    for (; slot >= 0; slot--) {
        uint32_t cue = cue_at(cues, slot);
        if (cue != kCueBeat && cue != kCueHeld) {
            return move_of(cue);
        }
    }
    return -1;
}

bool is_cue(uint32_t cue) {
    return cue == kCueBeat || move_of(cue) >= 0;
}

int nearest_cue(uint32_t cues, int32_t tick, int32_t slot_ticks) {
    int slot = tick / slot_ticks;
    int best = -1;
    int32_t best_distance = slot_ticks + 1;
    for (int i = slot - 1; i <= slot + 2; i++) {
        int32_t distance = std::abs(tick - i * slot_ticks);
        if (is_cue(cue_at(cues, i)) && distance < best_distance) {
            best_distance = distance;
            best = i;
        }
    }
    return best;
}

uint32_t automatic_moves(const Song& current) {
    static int last_slot = -1;
    int slot = (current.tick + 2) / current.slot_ticks;
    uint32_t cue = cue_at(current.cues, slot);
    int move = move_at(current.cues, slot);
    if (cue == kCueNone || move < 0) {
        return 0;
    }
    if (cue != kCueBeat && cue != kCueHeld && slot != last_slot) {
        last_slot = slot;
        return 0;
    }
    return kMoves[move].move;
}

bool dance_playing() {
    Song current;
    return song(current);
}

int dance_swing(uint32_t held, uint32_t report) {
    static uint32_t last = 0;
    static uint32_t swing_end = 0;
    static uint32_t holding = 0;
    static int sign = 1;
    static int hold_move = -1;
    static int done = -1;
    static int part = -1;
    static int32_t last_tick = 0;
    Song current;
    bool playing = song(current);
    if (playing && (g_dance_part != part || current.tick < last_tick)) {
        part = g_dance_part;
        done = -1;
        holding = 0;
    }
    if (playing) {
        last_tick = current.tick;
        static const bool automatic = std::getenv("WP_DANCE_AUTO") != nullptr;
        if (automatic) {
            held = automatic_moves(current);
        }
    }
    uint32_t pressed = held & ~last;
    last = held;
    bool swing = false;
    if (!playing) {
        holding = 0;
        swing = pressed != 0;
    } else {
        if (pressed) {
            int slot = nearest_cue(current.cues, current.tick, current.slot_ticks);
            int move = slot >= 0 ? move_at(current.cues, slot) : -1;
            holding = 0;
            if (move >= 0 && (pressed & kMoves[move].move)) {
                swing = true;
                done = slot;
                if (kMoves[move].move != attraction::kMovePose) {
                    holding = kMoves[move].move;
                    hold_move = move;
                }
            }
        }
        if (!(held & holding) || cue_at(current.cues, (current.tick + current.slot_ticks / 2) / current.slot_ticks) == kCueNone) {
            holding = 0;
        }
        if (holding && !swing) {
            int slot = (current.tick + 1) / current.slot_ticks;
            int32_t at = slot * current.slot_ticks;
            if (slot > done && current.tick + 1 >= at && is_cue(cue_at(current.cues, slot))) {
                if (move_at(current.cues, slot) == hold_move) {
                    swing = true;
                    done = slot;
                } else {
                    holding = 0;
                }
            }
        }
    }
    if (swing) {
        sign = -sign;
        swing_end = report + kSwingReports;
    }
    return static_cast<int32_t>(swing_end - report) > 0 ? sign : 0;
}

constexpr int kIconCount = 8;
constexpr int kIconSize = 160;
constexpr int kBadge = 58;
constexpr int kBadgeEdge = 5;
constexpr int kBadgeInset = 10;
constexpr int kBadgeWide = 104;
constexpr int kBadgeFont = 32;
constexpr uint32_t kArchiveMagic = 0x55aa382d;
constexpr uint32_t kTplMagic = 0x0020af30;
constexpr uint32_t kFormatCi8 = 9;
constexpr int64_t kSearchPeriodMs = 1000;
constexpr size_t kSearchChunk = 4 << 20;

struct ArchiveSearch {
    size_t range = 0;
    uint32_t offset = 0;
    int64_t resume = 0;
};
constexpr const char* kBombButtonName = "AtAButton00.tpl";
constexpr int kBombDiscRadius = 22;
constexpr int kBombGlyphHalf = 16;
constexpr int kBombGlyphDarkness = 330;
constexpr int kBombFont = 34;
constexpr uint32_t kBombInkMinAlpha = 24;

struct Icons {
    uint32_t dance = 0;
    uint32_t archive = 0;
    ArchiveSearch search;
    uint32_t tpl[kIconCount] = {};
    std::vector<uint8_t> original[kIconCount];
    std::string drawn;
};

Icons g_icons;

bool is_archive(uint32_t header) {
    return header && rd32(header) == kArchiveMagic && rd32(header + 4) == 0x20;
}

struct RamRange {
    uint32_t base;
    uint32_t size;
};

constexpr RamRange kRam[] = {{0x90000000u, 0x04000000u}, {0x80000000u, 0x01800000u}};

uint32_t archive_holding(const RamRange& range, uint32_t name) {
    for (uint32_t header = (name & ~3u) - 4; header > range.base && header + 0x40000 > name; header -= 4) {
        if (!is_archive(header)) {
            continue;
        }
        uint32_t count = rd32(header + 0x28);
        uint32_t names = header + 0x20 + count * 12;
        if (count > 1 && count < 10000 && name >= names && name < header + 0x20 + rd32(header + 8)) {
            return header;
        }
    }
    return 0;
}

uint32_t search_archive(ArchiveSearch& search, const std::string& wanted) {
    int64_t now = now_ms();
    if (now < search.resume) {
        return 0;
    }
    const RamRange& range = kRam[search.range];
    const char* start = reinterpret_cast<const char*>(host(range.base));
    const char* end = start + range.size;
    const char* from = start + search.offset;
    const char* to = std::min(end, from + kSearchChunk);
    const char* limit = std::min(end, to + wanted.size());
    std::boyer_moore_horspool_searcher searcher(wanted.begin(), wanted.end());
    for (const char* at = std::search(from, limit, searcher); at < to; at = std::search(at + 1, limit, searcher)) {
        if (at + wanted.size() >= end || at[wanted.size()] != 0) {
            continue;
        }
        if (uint32_t header = archive_holding(range, range.base + static_cast<uint32_t>(at - start))) {
            search = ArchiveSearch{};
            return header;
        }
    }
    search.offset = static_cast<uint32_t>(to - start);
    if (to == end) {
        search.offset = 0;
        search.range = (search.range + 1) % std::size(kRam);
        if (search.range == 0) {
            search.resume = now + kSearchPeriodMs;
        }
    }
    return 0;
}

uint32_t archive_file(uint32_t header, const char* name) {
    uint32_t count = rd32(header + 0x28);
    uint32_t names = header + 0x20 + count * 12;
    for (uint32_t i = 1; i < count; i++) {
        uint32_t node = header + 0x20 + i * 12;
        if (rd8(node) == 0 && guest_text_is(names + (rd32(node) & 0xffffff), name)) {
            return header + rd32(node + 4);
        }
    }
    return 0;
}

uint32_t tpl_at(uint32_t tpl, uint32_t value) {
    uint32_t address = value >= 0x80000000u ? value : tpl + value;
    return address >= tpl && address - tpl < 0x40000u ? address : 0;
}

struct Picture {
    uint32_t image = 0;
    int width = 0;
    int height = 0;
    int colours = 0;
    uint8_t rgba[256][4] = {};
};

bool picture(uint32_t tpl, Picture& result) {
    if (rd32(tpl) != kTplMagic || rd32(tpl + 4) != 1) {
        return false;
    }
    uint32_t table = tpl_at(tpl, rd32(tpl + 8));
    uint32_t image = table ? tpl_at(tpl, rd32(table)) : 0;
    uint32_t palette = table ? tpl_at(tpl, rd32(table + 4)) : 0;
    if (!image || !palette || rd32(image + 4) != kFormatCi8) {
        return false;
    }
    result.height = rd16(image);
    result.width = rd16(image + 2);
    result.image = tpl_at(tpl, rd32(image + 8));
    uint32_t colours = tpl_at(tpl, rd32(palette + 8));
    if (!result.image || !colours) {
        return false;
    }
    result.colours = std::min<int>(rd16(palette), 256);
    uint32_t format = rd32(palette + 4);
    for (int i = 0; i < result.colours; i++) {
        uint32_t v = rd16(colours + 2 * static_cast<uint32_t>(i));
        uint8_t* c = result.rgba[i];
        if (format == 2 && (v & 0x8000)) {
            c[0] = static_cast<uint8_t>((v >> 10 & 31) * 255 / 31);
            c[1] = static_cast<uint8_t>((v >> 5 & 31) * 255 / 31);
            c[2] = static_cast<uint8_t>((v & 31) * 255 / 31);
            c[3] = 255;
        } else if (format == 2) {
            c[0] = static_cast<uint8_t>((v >> 8 & 15) * 17);
            c[1] = static_cast<uint8_t>((v >> 4 & 15) * 17);
            c[2] = static_cast<uint8_t>((v & 15) * 17);
            c[3] = static_cast<uint8_t>((v >> 12 & 7) * 255 / 7);
        } else if (format == 1) {
            c[0] = static_cast<uint8_t>((v >> 11 & 31) * 255 / 31);
            c[1] = static_cast<uint8_t>((v >> 5 & 63) * 255 / 63);
            c[2] = static_cast<uint8_t>((v & 31) * 255 / 31);
            c[3] = 255;
        } else {
            c[0] = c[1] = c[2] = static_cast<uint8_t>(v);
            c[3] = static_cast<uint8_t>(v >> 8);
        }
    }
    return result.colours > 0;
}

uint32_t ci8_byte(const Picture& picture, int x, int y) {
    return picture.image + static_cast<uint32_t>(((y / 4) * ((picture.width + 7) / 8) + x / 8) * 32 + (y % 4) * 8 + x % 8);
}

int nearest_colour(const Picture& picture, uint32_t argb) {
    int r = argb >> 16 & 0xff;
    int g = argb >> 8 & 0xff;
    int b = argb & 0xff;
    int best = 0;
    long best_distance = -1;
    for (int i = 0; i < picture.colours; i++) {
        const uint8_t* c = picture.rgba[i];
        long da = (255 - c[3]) * 2;
        long dr = c[0] - r;
        long dg = c[1] - g;
        long db = c[2] - b;
        long distance = da * da + dr * dr + dg * dg + db * db;
        if (best_distance < 0 || distance < best_distance) {
            best_distance = distance;
            best = i;
        }
    }
    return best;
}

uint32_t darkest_colour(const Picture& picture) {
    int best = 0;
    int darkness = -1;
    for (int i = 0; i < picture.colours; i++) {
        const uint8_t* c = picture.rgba[i];
        int value = c[3] == 255 ? 765 - c[0] - c[1] - c[2] : -1;
        if (value > darkness) {
            darkness = value;
            best = i;
        }
    }
    const uint8_t* c = picture.rgba[best];
    return 0xff000000u | static_cast<uint32_t>(c[0]) << 16 | static_cast<uint32_t>(c[1]) << 8 | c[2];
}

void draw_arrow(canvas::Canvas& badge, attraction::Arrow arrow, uint32_t colour) {
    float centre = kBadge / 2.0f;
    float half = kBadge / 2.0f - kBadgeEdge - 8.0f;
    std::vector<std::array<float, 2>> shape = {{-half, 0.0f},         {0.0f, -half},        {0.0f, -half * 0.45f}, {half, -half * 0.45f},
                                                {half, half * 0.45f}, {0.0f, half * 0.45f}, {0.0f, half}};
    for (std::array<float, 2>& point : shape) {
        float x = point[0];
        float y = point[1];
        if (arrow == attraction::Arrow::Right) {
            x = -x;
        } else if (arrow == attraction::Arrow::Up) {
            std::swap(x, y);
        } else if (arrow == attraction::Arrow::Down) {
            std::swap(x, y);
            y = -y;
        }
        point = {centre + x, centre + y};
    }
    badge.fill_polygon(shape, colour);
}

std::vector<std::array<float, 2>> ring_points(float cx, float cy, float radius, int corners, float turn) {
    std::vector<std::array<float, 2>> points;
    for (int i = 0; i < corners; i++) {
        float angle = turn + 6.2831853f * static_cast<float>(i) / static_cast<float>(corners);
        points.push_back({cx + radius * std::cos(angle), cy + radius * std::sin(angle)});
    }
    return points;
}

void draw_shape(canvas::Canvas& target, attraction::Shape shape, int middle_x, int middle_y, uint32_t colour, uint32_t hollow) {
    float x = static_cast<float>(middle_x);
    float y = static_cast<float>(middle_y);
    if (shape == attraction::Shape::Cross) {
        target.cross(middle_x, middle_y, 12, 6, colour);
    } else if (shape == attraction::Shape::Circle) {
        target.fill_polygon(ring_points(x, y, 16.0f, 48, 0.0f), colour);
        target.fill_polygon(ring_points(x, y, 10.0f, 48, 0.0f), hollow);
    } else if (shape == attraction::Shape::Square) {
        target.fill(middle_x - 15, middle_y - 15, middle_x + 15, middle_y + 15, colour);
        target.fill(middle_x - 9, middle_y - 9, middle_x + 9, middle_y + 9, hollow);
    } else if (shape == attraction::Shape::Triangle) {
        target.fill_polygon(ring_points(x, y + 3.0f, 20.0f, 3, -1.5707963f), colour);
        target.fill_polygon(ring_points(x, y + 3.0f, 10.0f, 3, -1.5707963f), hollow);
    } else if (shape == attraction::Shape::SpaceBar) {
        target.fill_round(middle_x - 16, middle_y + 3, middle_x + 16, middle_y + 9, 3, colour);
        target.fill_round(middle_x - 16, middle_y - 7, middle_x - 10, middle_y + 9, 3, colour);
        target.fill_round(middle_x + 10, middle_y - 7, middle_x + 16, middle_y + 9, 3, colour);
    }
}

void draw_badge(const Picture& picture, const attraction::Label& label) {
    uint32_t dark = darkest_colour(picture);
    int padding = kBadgeEdge + 4;
    int size = kBadgeFont;
    canvas::Face face = canvas::make_face(canvas::FontId::Heavy, size);
    int width = kBadge;
    if (label.arrow == attraction::Arrow::None && label.shape == attraction::Shape::None) {
        int wanted = static_cast<int>(canvas::text_width(face, label.text)) + 2 * padding;
        width = std::clamp(wanted, kBadge, kBadgeWide);
        while (size > 12 && canvas::text_width(face, label.text) > width - 2 * padding) {
            face = canvas::make_face(canvas::FontId::Heavy, --size);
        }
    }
    canvas::Canvas badge;
    badge.width = width;
    badge.height = kBadge;
    badge.pixels.assign(static_cast<size_t>(width) * kBadge, 0);
    badge.fill_round(0, 0, width, kBadge, 14, dark);
    badge.fill_round(kBadgeEdge, kBadgeEdge, width - kBadgeEdge, kBadge - kBadgeEdge, 10, 0xffffffffu);
    if (label.arrow != attraction::Arrow::None) {
        draw_arrow(badge, label.arrow, dark);
    } else if (label.shape != attraction::Shape::None) {
        draw_shape(badge, label.shape, kBadge / 2, kBadge / 2, dark, 0xffffffffu);
    } else {
        badge.text(face, dark, label.text, padding, kBadgeEdge, width - padding, kBadge - kBadgeEdge, canvas::Align::Center, true);
    }
    int left = kIconSize - width - kBadgeInset;
    int top = kIconSize - kBadge - kBadgeInset;
    for (int y = 0; y < kBadge; y++) {
        for (int x = 0; x < width; x++) {
            uint32_t pixel = badge.pixels[static_cast<size_t>(y) * width + x];
            if ((pixel >> 24) >= 128) {
                wr8(ci8_byte(picture, left + x, top + y), static_cast<uint8_t>(nearest_colour(picture, pixel)));
            }
        }
    }
}

void forget_icons() {
    g_icons.archive = 0;
    for (int i = 0; i < kIconCount; i++) {
        g_icons.tpl[i] = 0;
        g_icons.original[i].clear();
    }
    g_icons.drawn.clear();
}

void label_icons(uint32_t dance) {
    if (dance != g_icons.dance) {
        g_icons.dance = dance;
        forget_icons();
    }
    if (!is_archive(g_icons.archive) || !g_icons.tpl[0] || rd32(g_icons.tpl[0]) != kTplMagic) {
        forget_icons();
        g_icons.archive = search_archive(g_icons.search, "At01UIDanceIcon00.tpl");
        if (!g_icons.archive) {
            return;
        }
        g_icons.search.resume = now_ms() + kSearchPeriodMs;
        for (int i = 0; i < kIconCount; i++) {
            char name[32];
            std::snprintf(name, sizeof name, "At01UIDanceIcon%02d.tpl", i);
            g_icons.tpl[i] = archive_file(g_icons.archive, name);
        }
        log::write("game", "dance icons at %08x", g_icons.archive);
    }
    attraction::Label labels[kMoveCount];
    std::string key;
    for (int m = 0; m < kMoveCount; m++) {
        labels[m] = attraction::move_label(kMoves[m].move);
        key += std::to_string(static_cast<int>(labels[m].arrow)) + std::to_string(static_cast<int>(labels[m].shape)) + labels[m].text + '\n';
    }
    if (key == g_icons.drawn) {
        return;
    }
    g_icons.drawn = key;
    for (int m = 0; m < kMoveCount; m++) {
        int icon = kMoves[m].icon;
        Picture current;
        if (!g_icons.tpl[icon] || !picture(g_icons.tpl[icon], current) || current.width != kIconSize || current.height != kIconSize) {
            continue;
        }
        std::vector<uint8_t>& original = g_icons.original[icon];
        uint8_t* pixels = host(current.image);
        if (original.empty()) {
            original.assign(pixels, pixels + kIconSize * kIconSize);
        }
        std::memcpy(pixels, original.data(), original.size());
        if (labels[m].arrow != attraction::Arrow::None || labels[m].shape != attraction::Shape::None || !labels[m].text.empty()) {
            draw_badge(current, labels[m]);
        }
    }
}

struct BombButton {
    uint32_t archive = 0;
    uint32_t tpl = 0;
    ArchiveSearch search;
    std::vector<uint8_t> original;
    std::string drawn;
};

BombButton g_bomb_button;

bool dark_colour(const Picture& picture, uint8_t index) {
    const uint8_t* c = picture.rgba[index];
    return c[3] >= 128 && c[0] + c[1] + c[2] < kBombGlyphDarkness;
}

void draw_bomb_button(const Picture& picture, const attraction::Label& label) {
    int middle_x = picture.width / 2;
    int middle_y = picture.height / 2;
    int glyph = -1;
    int glyph_darkness = -1;
    for (int dy = -kBombGlyphHalf; dy <= kBombGlyphHalf; dy++) {
        int y = middle_y + dy;
        int reach = static_cast<int>(std::sqrt(static_cast<double>(kBombDiscRadius * kBombDiscRadius - dy * dy)));
        uint8_t fill = rd8(ci8_byte(picture, middle_x - reach + 2, y));
        for (int x = middle_x - kBombGlyphHalf; x <= middle_x + kBombGlyphHalf; x++) {
            uint32_t at = ci8_byte(picture, x, y);
            uint8_t index = rd8(at);
            if (dark_colour(picture, index)) {
                const uint8_t* c = picture.rgba[index];
                int darkness = 765 - c[0] - c[1] - c[2];
                if (darkness > glyph_darkness) {
                    glyph_darkness = darkness;
                    glyph = index;
                }
            }
            wr8(at, fill);
        }
    }
    if (glyph < 0) {
        return;
    }
    const uint8_t* g = picture.rgba[glyph];
    uint32_t ink = 0xff000000u | static_cast<uint32_t>(g[0]) << 16 | static_cast<uint32_t>(g[1]) << 8 | g[2];
    const uint8_t* h = picture.rgba[rd8(ci8_byte(picture, middle_x, middle_y))];
    uint32_t hollow = 0xff000000u | static_cast<uint32_t>(h[0]) << 16 | static_cast<uint32_t>(h[1]) << 8 | h[2];
    canvas::Canvas symbol;
    symbol.width = picture.width;
    symbol.height = picture.height;
    symbol.pixels.assign(static_cast<size_t>(picture.width) * picture.height, 0);
    if (label.shape != attraction::Shape::None) {
        draw_shape(symbol, label.shape, middle_x, middle_y, ink, hollow);
    } else {
        int room = 2 * kBombDiscRadius - 8;
        int size = kBombFont;
        canvas::Face face = canvas::make_face(canvas::FontId::Heavy, size);
        while (size > 10 && canvas::text_width(face, label.text) > room) {
            face = canvas::make_face(canvas::FontId::Heavy, --size);
        }
        symbol.text(face, ink, label.text, middle_x - room / 2, 0, middle_x + room / 2, picture.height, canvas::Align::Center, true);
    }
    for (int y = 0; y < picture.height; y++) {
        for (int x = 0; x < picture.width; x++) {
            uint32_t pixel = symbol.pixels[static_cast<size_t>(y) * picture.width + x];
            uint32_t alpha = pixel >> 24;
            if (alpha < kBombInkMinAlpha) {
                continue;
            }
            uint32_t at = ci8_byte(picture, x, y);
            const uint8_t* below = picture.rgba[rd8(at)];
            uint32_t mixed = 0xff000000u;
            for (int channel = 0; channel < 3; channel++) {
                uint32_t ink_part = pixel >> (16 - 8 * channel) & 0xff;
                uint32_t value = (ink_part * alpha + below[channel] * (255 - alpha) + 127) / 255;
                mixed |= value << (16 - 8 * channel);
            }
            wr8(at, static_cast<uint8_t>(nearest_colour(picture, mixed)));
        }
    }
}

void label_bomb_button() {
    BombButton& state = g_bomb_button;
    if (!is_archive(state.archive) || !state.tpl || rd32(state.tpl) != kTplMagic) {
        state.original.clear();
        state.drawn.clear();
        state.archive = search_archive(state.search, kBombButtonName);
        state.tpl = state.archive ? archive_file(state.archive, kBombButtonName) : 0;
        if (!state.tpl) {
            if (state.archive) {
                state.search.resume = now_ms() + kSearchPeriodMs;
            }
            return;
        }
        log::write("game", "bomb button at %08x", state.tpl);
    }
    attraction::Label label = attraction::move_label(attraction::kMovePose);
    std::string key = std::to_string(static_cast<int>(label.shape)) + label.text;
    if (key == state.drawn) {
        return;
    }
    Picture current;
    if (!picture(state.tpl, current) || current.width > 64 || current.height > 64) {
        return;
    }
    state.drawn = key;
    uint8_t* pixels = host(current.image);
    size_t bytes = static_cast<size_t>((current.width + 7) / 8) * ((current.height + 3) / 4) * 32;
    if (state.original.empty()) {
        state.original.assign(pixels, pixels + bytes);
    }
    std::memcpy(pixels, state.original.data(), state.original.size());
    if (label.shape != attraction::Shape::None || !label.text.empty()) {
        draw_bomb_button(current, label);
    }
}

void note_dance(Cpu& c, int part) {
    static bool registered = false;
    if (!registered) {
        registered = true;
        attraction::set_dance(dance_swing, dance_playing);
    }
    uint32_t dance = c.r[3];
    if (dance != g_dance) {
        log::write("game", "dance at %08x, part %d, %u ticks a slot, windows %d and %d", dance, part + 1, rd32(dance + kDanceSlotTicks),
                   static_cast<int32_t>(rd32(dance + kDanceGreatWindow)), static_cast<int32_t>(rd32(dance + kDancePoseWindow)));
    }
    g_dance = dance;
    g_dance_vtable = rd32(dance);
    g_dance_part = part;
    g_dance_seen = now_ms();
    label_icons(dance);
}

}

void bash_step(Cpu& c, HleFunction original) {
    uint32_t bash = c.r[3];
    original(c);
    g_attraction_score = static_cast<int32_t>(rd32(bash + kBashScore));
}

void flight_score(Cpu& c, HleFunction original) {
    uint32_t flight = c.r[3];
    original(c);
    g_attraction_score = static_cast<int32_t>(rd32(flight + kFlightScore));
}

void cake_score(Cpu& c, HleFunction original) {
    uint32_t cake = c.r[3];
    original(c);
    g_attraction_score = static_cast<int32_t>(rd32(cake + kCakeScore));
}

void dance_frame(Cpu& c, HleFunction original) {
    g_attraction_score = static_cast<int32_t>(rd32(c.r[3] + kDanceScore));
    note_dance(c, 0);
    original(c);
}

void dance_frame_second_part(Cpu& c, HleFunction original) {
    note_dance(c, 1);
    original(c);
}

void dance_judge(Cpu& c, HleFunction original) {
    static uint32_t late_dance = 0;
    static int32_t late_slot = -1;
    static uint32_t late_player = 0;
    uint32_t dance = c.r[3];
    uint32_t player = c.r[4];
    uint32_t cues = c.r[5];
    int32_t slot_ticks = static_cast<int32_t>(rd32(dance + kDanceSlotTicks));
    if (player >= 4 || slot_ticks <= 0 || slot_ticks > 1000) {
        original(c);
        return;
    }
    int32_t half = slot_ticks / 2;
    int32_t at = static_cast<int32_t>(c.r[8]) + half + static_cast<int32_t>(rd32(dance + kDanceTickOffset));
    int32_t slot = at >= 0 ? at / slot_ticks : -1;
    int32_t from_centre = at - slot * slot_ticks - half;
    uint32_t cue = slot >= 0 && slot < kChartSlots ? rd32(cues + 4 * static_cast<uint32_t>(slot)) : kCueNone;
    uint32_t swings = dance + kDancePoseSwings + 4 * player;
    uint32_t verdict = dance + kDanceVerdicts + 4 * player;
    bool pose = (cue & 0xf0) == kCuePose && rd32(verdict) == 0;
    if (pose && c.r[6] != 0 && from_centre >= 0 && from_centre < half - 1 && rd32(swings) == 0) {
        wr32(swings, 1);
        bool in_time = from_centre <= static_cast<int32_t>(rd32(dance + kDanceGreatWindow));
        late_dance = in_time ? dance : 0;
        late_slot = slot;
        late_player = player;
    }
    bool lenient = pose && dance == late_dance && slot == late_slot && player == late_player;
    uint32_t still_window = rd32(dance + kDancePoseWindow);
    if (lenient) {
        wr32(dance + kDancePoseWindow, static_cast<uint32_t>(half - 1));
    }
    original(c);
    if (lenient) {
        wr32(dance + kDancePoseWindow, still_window);
    }
}

namespace {

constexpr const char* kPortraitFiles[] = {"IcPikachu.tpl", "IcMijumaru.tpl", "IcTsutarja.tpl", "IcPokabu.tpl"};

}

void find_portraits() {
    static ArchiveSearch search;
    static bool found = false;
    uint32_t archive = found ? 0 : search_archive(search, kPortraitFiles[0]);
    if (archive == 0) {
        return;
    }
    std::vector<options::Image> portraits;
    for (const char* file : kPortraitFiles) {
        uint32_t tpl = archive_file(archive, file);
        Picture source;
        if (tpl == 0 || !picture(tpl, source)) {
            return;
        }
        options::Image image;
        image.width = static_cast<uint32_t>(source.width);
        image.height = static_cast<uint32_t>(source.height);
        for (int y = 0; y < source.height; y++) {
            for (int x = 0; x < source.width; x++) {
                const uint8_t* c = source.rgba[rd8(ci8_byte(source, x, y))];
                image.pixels.push_back(static_cast<uint32_t>(c[3]) << 24 | static_cast<uint32_t>(c[0]) << 16 | static_cast<uint32_t>(c[1]) << 8 | c[2]);
            }
        }
        portraits.push_back(std::move(image));
    }
    found = true;
    log::write("coop", "player portraits found, %u x %u", portraits[0].width, portraits[0].height);
    hint::set_portraits(std::move(portraits));
}

void show_players(const std::vector<uint32_t>& away) {
    std::vector<std::pair<uint32_t, hint::Player>> players;
    auto add = [&](uint32_t id, uint32_t hero) {
        bool ready = std::find(away.begin(), away.end(), id) == away.end();
        players.push_back({coop_place(id), {hero, ready}});
    };
    std::string name;
    uint32_t hero = 0;
    uint32_t zone = 0;
    online::own_state(name, hero, zone);
    add(online::own_id(), hero);
    for (const presence::Peer& peer : online::peers()) {
        if (peer.zone == disc::current_field()) {
            add(peer.id, peer.pose.character);
        }
    }
    std::sort(players.begin(), players.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<hint::Player> shown;
    for (const auto& [place, player] : players) {
        shown.push_back(player);
    }
    hint::players(shown);
}

void show_waiting(const std::vector<uint32_t>& away) {
    online::set_holds(true);
    show_players(away);
}

void clear_waiting() {
    online::set_holds(false);
    hint::players({});
}

}
