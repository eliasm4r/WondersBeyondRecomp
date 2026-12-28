#include "wp/achievements.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#elif !defined(__SWITCH__)
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

#include "wp/log.h"
#include "wp/update_check.h"

namespace wp::achievements {

namespace {

constexpr size_t kLongestLine = 256 * 1024;

std::mutex g_lock;
bool g_started = false;
bool g_live = false;
std::atomic<bool> g_quiet{false};
std::mutex g_states_lock;
std::vector<State> g_states;
std::string g_incoming;

struct Unlock {
    int64_t when = 0;
    bool fresh = false;
    bool earned = false;
    int progress = 0;
    int goal = 0;
};

std::map<std::string, Unlock> g_dates;
std::map<std::string, std::vector<std::string>> g_cheated;
std::string g_dates_path;
std::atomic<bool> g_locked{false};
std::atomic<bool> g_playing{false};
constexpr const char* kCheated = "@cheated";

void save_dates(const std::string& path, const std::string& text) {
    std::string temporary = path + ".tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file.write(text.data(), static_cast<std::streamsize>(text.size()));
        if (!file.flush()) {
            return;
        }
    }
    std::error_code error;
    std::filesystem::rename(temporary, path, error);
}

#ifdef __SWITCH__
// The card needs 50 to 120 ms for this file. The game writes it whenever progress is made, so waiting for it there stopped
// the picture and the sound.
struct Writer {
    std::mutex lock;
    std::condition_variable wake;
    std::string path;
    std::string text;
    bool waiting = false;
    bool writing = false;
    bool started = false;
};
Writer g_writer;

void write_in_background() {
    while (true) {
        std::unique_lock<std::mutex> hold(g_writer.lock);
        g_writer.wake.wait(hold, [] { return g_writer.waiting; });
        g_writer.waiting = false;
        g_writer.writing = true;
        std::string path = g_writer.path;
        std::string text = std::move(g_writer.text);
        hold.unlock();
        save_dates(path, text);
        hold.lock();
        g_writer.writing = false;
        g_writer.wake.notify_all();
    }
}

void hand_over(const std::string& path, std::string text) {
    std::lock_guard<std::mutex> hold(g_writer.lock);
    g_writer.path = path;
    g_writer.text = std::move(text); // Always the whole file, so a newer one replaces one still waiting.
    g_writer.waiting = true;
    if (!g_writer.started) {
        g_writer.started = true;
        std::thread(write_in_background).detach();
    }
    g_writer.wake.notify_all();
}
#else
void hand_over(const std::string& path, std::string text) {
    save_dates(path, text);
}
#endif

void write_dates() {
    if (g_dates_path.empty()) {
        return;
    }
    std::ostringstream file;
    for (const auto& [name, unlock] : g_dates) {
        file << name << ' ' << unlock.when << ' ' << (unlock.fresh ? 1 : 0) << ' ' << (unlock.earned ? 1 : 0) << ' ' << unlock.progress << ' ' << unlock.goal << '\n';
    }
    for (const auto& [save, earned] : g_cheated) {
        file << kCheated << ' ' << save;
        for (const std::string& name : earned) {
            file << ' ' << name;
        }
        file << '\n';
    }
    hand_over(g_dates_path, file.str());
}

void take(const char* data, size_t size) {
    g_incoming.append(data, size);
    size_t end;
    while ((end = g_incoming.find('\n')) != std::string::npos) {
        std::string line = g_incoming.substr(0, end);
        g_incoming.erase(0, end + 1);
        if (line.find("\"t\":\"quiet\"") != std::string::npos) {
            g_quiet = true;
        }
    }
    if (g_incoming.size() > kLongestLine) {
        g_incoming.clear();
    }
}

#ifdef _WIN32
HANDLE g_pipe = INVALID_HANDLE_VALUE;

bool connect(const char* session) {
    std::string path = std::strncmp(session, "\\\\.\\pipe\\", 9) == 0 ? session : std::string("\\\\.\\pipe\\") + session;
    g_pipe = CreateFileA(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    return g_pipe != INVALID_HANDLE_VALUE;
}

void disconnect() {
    CloseHandle(g_pipe);
    g_pipe = INVALID_HANDLE_VALUE;
}

bool connected() {
    return g_pipe != INVALID_HANDLE_VALUE;
}

void drain() {
    char buffer[4096];
    DWORD available = 0;
    while (PeekNamedPipe(g_pipe, nullptr, 0, nullptr, &available, nullptr) && available > 0) {
        DWORD got = 0;
        if (!ReadFile(g_pipe, buffer, available < sizeof buffer ? available : sizeof buffer, &got, nullptr) || got == 0) {
            return;
        }
        take(buffer, got);
    }
}

bool write(const std::string& line) {
    DWORD written = 0;
    return WriteFile(g_pipe, line.data(), static_cast<DWORD>(line.size()), &written, nullptr) && written == line.size();
}
#elif defined(__SWITCH__)
bool connect(const char*) { return false; }
void disconnect() {}
bool connected() { return false; }
void drain() {}
bool write(const std::string&) { return false; }
#else
int g_socket = -1;

bool connect(const char* session) {
    sockaddr_un address{};
    if (std::strlen(session) >= sizeof address.sun_path) {
        return false;
    }
    address.sun_family = AF_UNIX;
    std::snprintf(address.sun_path, sizeof address.sun_path, "%s", session);
    g_socket = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (g_socket >= 0 && ::connect(g_socket, reinterpret_cast<sockaddr*>(&address), sizeof address) == 0) {
        return true;
    }
    if (g_socket >= 0) {
        ::close(g_socket);
    }
    g_socket = -1;
    return false;
}

void disconnect() {
    ::close(g_socket);
    g_socket = -1;
}

bool connected() {
    return g_socket >= 0;
}

void drain() {
    char buffer[4096];
    ssize_t got;
    while ((got = ::recv(g_socket, buffer, sizeof buffer, MSG_DONTWAIT)) > 0) {
        take(buffer, static_cast<size_t>(got));
    }
}

bool write(const std::string& line) {
    return ::send(g_socket, line.data(), line.size(), MSG_NOSIGNAL) == static_cast<ssize_t>(line.size());
}
#endif

void send(const std::string& json) {
    std::lock_guard<std::mutex> lock(g_lock);
    if (!connected()) {
        return;
    }
    drain();
    if (!write(json + "\n")) {
        log::write("achievements", "the launcher closed the achievements channel");
        disconnect();
    }
}

}

void start(const char* console, const char* game) {
    {
        std::lock_guard<std::mutex> lock(g_lock);
        const char* session = std::getenv("RL_SESSION");
        if (g_started || !session || !*session) {
            return;
        }
        g_started = true;
        if (!connect(session)) {
            log::write("achievements", "cannot open the launcher's achievements channel");
            return;
        }
    }
    log::write("achievements", "connected to the launcher's achievements channel");
    send(std::string("{\"t\":\"hello\",\"sdk\":1,\"console\":\"") + console + "\",\"memory\":false,\"game\":\"" + game + "\",\"version\":\"" +
         update::version() + "\"}");
}

void poll() {
    std::lock_guard<std::mutex> lock(g_lock);
    if (connected()) {
        drain();
    }
}

bool quiet() {
    return g_quiet;
}

void keep_dates(const std::string& path) {
    std::lock_guard<std::mutex> lock(g_states_lock);
    g_dates_path = path;
    std::ifstream file(path);
    std::string line;
    while (std::getline(file, line)) {
        std::istringstream fields(line);
        std::string name;
        if (line.rfind(kCheated, 0) == 0) {
            std::string save;
            fields >> name >> save;
            std::vector<std::string> earned;
            while (fields >> name) {
                earned.push_back(name);
            }
            g_cheated[save] = earned;
            continue;
        }
        Unlock unlock;
        int fresh = 0;
        int earned = 0;
        if (fields >> name >> unlock.when >> fresh) {
            fields >> earned >> unlock.progress >> unlock.goal;
            unlock.fresh = fresh != 0;
            unlock.earned = earned != 0 || unlock.when > 0;
            g_dates[name] = unlock;
        }
    }
}

void finish_writing() {
#ifdef __SWITCH__
    std::unique_lock<std::mutex> hold(g_writer.lock);
    g_writer.wake.wait_for(hold, std::chrono::seconds(2), [] { return !g_writer.waiting && !g_writer.writing; });
#endif
}

void unlocked(const std::string& name) {
    std::lock_guard<std::mutex> lock(g_states_lock);
    Unlock& unlock = g_dates[name];
    unlock.when = static_cast<int64_t>(std::time(nullptr));
    unlock.fresh = true;
    unlock.earned = true;
    write_dates();
}

void seen(const std::string& name) {
    std::lock_guard<std::mutex> lock(g_states_lock);
    auto found = g_dates.find(name);
    if (found == g_dates.end() || !found->second.fresh) {
        return;
    }
    found->second.fresh = false;
    write_dates();
}

bool cheated_save(const std::string& save, std::vector<std::string>& earned) {
    std::lock_guard<std::mutex> lock(g_states_lock);
    auto found = g_cheated.find(save);
    if (found == g_cheated.end()) {
        return false;
    }
    earned = found->second;
    return true;
}

void mark_cheated(const std::string& save, const std::vector<std::string>& earned) {
    std::lock_guard<std::mutex> lock(g_states_lock);
    g_cheated[save] = earned;
    write_dates();
}

void clear_cheated(const std::string& save) {
    std::lock_guard<std::mutex> lock(g_states_lock);
    if (g_cheated.erase(save)) {
        write_dates();
    }
}

void set_locked(bool locked) {
    g_locked = locked;
}

bool locked() {
    return g_locked;
}

void set_playing(bool playing) {
    g_playing = playing;
}

bool playing() {
    return g_playing;
}

void publish(std::vector<State> states, bool from_save) {
    std::lock_guard<std::mutex> lock(g_states_lock);
    g_states = std::move(states);
    g_live = g_live || from_save;
    if (!from_save) {
        return;
    }
    bool changed = false;
    for (const State& state : g_states) {
        Unlock& unlock = g_dates[state.name];
        if (unlock.earned != state.earned || unlock.progress != state.progress || unlock.goal != state.goal) {
            unlock.earned = state.earned;
            unlock.progress = state.progress;
            unlock.goal = state.goal;
            changed = true;
        }
    }
    if (changed) {
        write_dates();
    }
}

std::vector<State> states() {
    std::lock_guard<std::mutex> lock(g_states_lock);
    std::vector<State> result = g_states;
    for (State& state : result) {
        auto found = g_dates.find(state.name);
        if (!g_live && found != g_dates.end()) {
            state.earned = found->second.earned;
            state.progress = found->second.progress;
            state.goal = found->second.goal > 0 ? found->second.goal : state.goal;
        }
        if (state.earned && found != g_dates.end()) {
            state.unlocked_at = found->second.when;
            state.fresh = found->second.fresh;
        }
    }
    return result;
}

void event(const char* name, uint64_t frame) {
    log::write("achievements", "event %s", name);
    send(std::string("{\"t\":\"event\",\"name\":\"") + name + "\",\"frame\":" + std::to_string(frame) + "}");
}

void save_loaded(uint64_t frame) {
    send("{\"t\":\"save_loaded\",\"frame\":" + std::to_string(frame) + "}");
}

void casual(const char* reason) {
    log::write("achievements", "casual: %s", reason);
    send(std::string("{\"t\":\"casual\",\"reason\":\"") + reason + "\"}");
}

}
