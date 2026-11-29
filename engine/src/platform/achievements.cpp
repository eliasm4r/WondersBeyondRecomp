#include "wp/achievements.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

#ifdef _WIN32
#include <windows.h>
#else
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
std::atomic<bool> g_quiet{false};
std::mutex g_states_lock;
std::vector<State> g_states;
std::string g_incoming;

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

void publish(std::vector<State> states) {
    std::lock_guard<std::mutex> lock(g_states_lock);
    g_states = std::move(states);
}

std::vector<State> states() {
    std::lock_guard<std::mutex> lock(g_states_lock);
    return g_states;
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
