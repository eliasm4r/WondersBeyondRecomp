#ifdef _WIN32
#include <windows.h>
#include <timeapi.h>
#endif
#ifdef __3DS__
#include <3ds.h>

#include "wp/memory.h"

extern "C" {
u32 __ctru_linear_heap_size = (105u << 20) - ((wp::kMemorySize + 0xFFFu) & ~0xFFFu);
u32 __ctru_heap_size = 26u << 20;
}
#endif

#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <cstring>
#include <exception>
#include <filesystem>
#include <string>
#include <thread>
#include <utility>

#include "wp/achievements.h"
#include "wp/discord.h"
#include "wp/cloud_sync.h"
#include "wp/update_check.h"
#include "wp/big_stack.h"
#include "wp/boot.h"
#include "wp/cpu.h"
#include "wp/exi.h"
#include "wp/disc.h"
#include "wp/dol.h"
#include "wp/game.h"
#include "wp/host_stacks.h"
#include "wp/gx.h"
#include "wp/input.h"
#include "wp/log.h"
#include "wp/nand.h"
#include "wp/options_window.h"
#include "wp/perf.h"
#include "wp/ipc.h"
#include "wp/settings.h"
#include "wp/stall_watch.h"
#include "wp/threads.h"
#include "wp/video.h"
#include "wp/watch.h"
#include "wp/play_time.h"
#include "wp/runtime.h"

#ifdef __ANDROID__
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <android/log.h>
#include <unistd.h>

#include <thread>
#endif

#ifdef _WIN32
extern "C" {
__declspec(dllexport) DWORD NvOptimusEnablement = 1;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}
#endif

namespace {

#ifdef _WIN32
// Native frames of the crashing thread as module+offset, which addr2line or the linker map turn into functions.
void print_host_stack(const CONTEXT& crashed) {
    CONTEXT context = crashed;
    for (int depth = 0; depth < 32 && context.Rip != 0; depth++) {
        HMODULE module = nullptr;
        char name[MAX_PATH] = "?";
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCSTR>(context.Rip), &module)) {
            GetModuleFileNameA(module, name, sizeof name);
        }
        const char* file = std::strrchr(name, 92);
        unsigned long long offset = context.Rip - reinterpret_cast<uintptr_t>(module);
        std::fprintf(stderr, "host frame %d: %s+%llx", depth, file ? file + 1 : name, offset);
        std::fputc(10, stderr);
        wp::log::write("crash", "host frame %d: %s+%llx", depth, file ? file + 1 : name, offset);
        DWORD64 image_base = 0;
        PRUNTIME_FUNCTION function = RtlLookupFunctionEntry(context.Rip, &image_base, nullptr);
        if (!function) {
            context.Rip = *reinterpret_cast<DWORD64*>(context.Rsp);
            context.Rsp += 8;
            continue;
        }
        void* handler_data = nullptr;
        DWORD64 frame = 0;
        RtlVirtualUnwind(UNW_FLAG_NHANDLER, image_base, context.Rip, function, &context, &handler_data, &frame, nullptr);
    }
}

LONG WINAPI report_crash(EXCEPTION_POINTERS* info) {
    const EXCEPTION_RECORD* record = info->ExceptionRecord;
    wp::log::write("crash", "exception %08lx at host address %p (module offset %llx)", record->ExceptionCode, record->ExceptionAddress,
                   static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(record->ExceptionAddress) - reinterpret_cast<uintptr_t>(GetModuleHandle(nullptr))));
    std::fprintf(stderr, "crash: exception %08lx at host address %p (module offset %llx)", record->ExceptionCode, record->ExceptionAddress,
                 static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(record->ExceptionAddress) - reinterpret_cast<uintptr_t>(GetModuleHandle(nullptr))));
    if (record->NumberParameters >= 2 && (record->ExceptionCode == EXCEPTION_ACCESS_VIOLATION)) {
        std::fprintf(stderr, ", %s address %p (guest memory offset %llx)", record->ExceptionInformation[0] ? "writing" : "reading",
                     reinterpret_cast<void*>(record->ExceptionInformation[1]),
                     static_cast<unsigned long long>(record->ExceptionInformation[1] - reinterpret_cast<uintptr_t>(wp::g_memory)));
    }
    std::fputc(10, stderr);
    wp::log::flush();
    print_host_stack(*info->ContextRecord);
    wp::print_guest_registers();
    wp::print_call_stack();
    wp::print_thread_stacks();
    std::fflush(stderr);
    return EXCEPTION_EXECUTE_HANDLER;
}
#endif

void report_crash(int signal) {
    std::fprintf(stderr, "crash: signal %d", signal);
    std::fputc(10, stderr);
    wp::log::write("crash", "signal %d", signal);
    wp::log::flush();
    wp::print_guest_registers();
    wp::print_call_stack();
    wp::print_thread_stacks();
    std::fflush(stderr);
    std::_Exit(128 + signal);
}

void report_terminate() {
    try {
        std::exception_ptr pending = std::current_exception();
        if (pending) {
            std::rethrow_exception(pending);
        }
        std::fputs("crash: terminate called without an exception", stderr);
        wp::log::write("crash", "terminate called without an exception");
    } catch (const std::exception& error) {
        std::fprintf(stderr, "crash: unhandled exception: %s", error.what());
        wp::log::write("crash", "unhandled exception: %s", error.what());
    } catch (...) {
        std::fputs("crash: unhandled exception of an unknown type", stderr);
        wp::log::write("crash", "unhandled exception of an unknown type");
    }
    std::fputc(10, stderr);
    wp::log::flush();
    wp::print_guest_registers();
    wp::print_call_stack();
    wp::print_thread_stacks();
    std::fflush(stderr);
    std::_Exit(134);
}

void move_old_game_folder() {
    namespace fs = std::filesystem;
    const wp::game::Description& game = wp::game::description();
    fs::path old_folder = fs::path("games") / game.short_name;
    fs::path folder = fs::path(game.settings_file).parent_path();
    std::error_code error;
    if (folder.empty() || !fs::is_directory(old_folder, error)) {
        return;
    }
    fs::create_directories(folder, error);
    for (const char* name : {"disc", "extracted", "nand", "backups", "cloud_sync.txt", "textures", "settings.ini", "stats.ini", "achievements.txt"}) {
        if (fs::exists(old_folder / name, error) && !fs::exists(folder / name, error)) {
            fs::rename(old_folder / name, folder / name, error);
        }
    }
}

void use_default_log() {
    if (std::getenv("WP_LOG_FILE") || std::getenv("WP_HEADLESS")) {
        return;
    }
    std::error_code error;
    std::filesystem::create_directories("logs", error);
    std::filesystem::rename("logs/pokepark2.log", "logs/pokepark2.previous.log", error);
#ifdef _WIN32
    _putenv_s("WP_LOG_FILE", "logs/pokepark2.log");
#else
    setenv("WP_LOG_FILE", "logs/pokepark2.log", 1);
#endif
}

std::string g_second_game_data;

#ifdef _WIN32
bool enter_second_game() {
    namespace fs = std::filesystem;
    static HANDLE running = CreateMutexA(nullptr, FALSE, "WondersBeyondRecompRunning");
    if (!running || GetLastError() != ERROR_ALREADY_EXISTS || std::getenv("WP_ROOT")) {
        return true;
    }
    const wp::game::Description& game = wp::game::description();
    const fs::path folder = fs::path(game.settings_file).parent_path();
    const fs::path root = "second_game";
    const fs::path target = root / folder;
    std::error_code error;
    std::string data = fs::absolute(game.data_directory, error).string();
    if (!error) {
        fs::create_directories(target, error);
    }
    if (!error && !fs::exists(target / "nand", error)) {
        fs::remove_all(target / "nand.partial", error);
        fs::copy(game.nand_directory, target / "nand.partial", fs::copy_options::recursive, error);
        if (!error) {
            fs::rename(target / "nand.partial", target / "nand", error);
        }
    }
    if (!error) {
        for (const char* name : {"settings.ini", "stats.ini", "achievements.txt", "shaders.bin"}) {
            std::error_code optional;
            fs::copy_file(folder / name, target / name, fs::copy_options::skip_existing, optional);
        }
        fs::current_path(root, error);
    }
    if (error) {
        MessageBoxA(nullptr, ("The second game could not get its own save folder: " + error.message()).c_str(), "PokePark 2: Wonders Beyond", MB_ICONERROR);
        return false;
    }
    g_second_game_data = std::move(data);
    return true;
}
#endif

void log_machine() {
#ifdef _WIN32
    SYSTEM_POWER_STATUS power{};
    GetSystemPowerStatus(&power);
    wp::log::write("boot", "%s, %u logical processors, %s", wp::perf::cpu_name().c_str(), std::thread::hardware_concurrency(),
                   power.ACLineStatus == 1 ? "on mains power" : power.ACLineStatus == 0 ? "on battery" : "power source unknown");
#endif
}

}

int run(int argc, char** argv) {
    wp::settings::load(wp::game::description().settings_file);
    if (!std::getenv("WP_HEADLESS")) {
        wp::play_time::start(wp::play_time::stats_path(wp::game::description().settings_file));
        wp::achievements::keep_dates((std::filesystem::path(wp::game::description().settings_file).parent_path() / "achievements.txt").string());
    }
    if (!g_second_game_data.empty()) {
        for (const auto& [key, value] : {std::pair<const char*, const char*>{"video.fullscreen", "0"}, {"video.scale", "2"}, {"video.fps", "60"}, {"video.bug_recorder", "0"},
                                         {"input.gamepads", "0"}, {"input.real_wiimotes", "0"}, {"input.joycon_pairs", "0"}, {"audio.mute", "1"},
                                         {"system.discord", "0"}, {"system.check_updates", "0"}}) {
            wp::settings::store(key, value);
        }
        if (wp::settings::text("online.name", nullptr) == "Player") {
            wp::settings::store("online.name", "Player2");
        }
    }
    wp::input::upgrade_bindings();
    std::string extracted = argc > 1 ? argv[1] : !g_second_game_data.empty() ? g_second_game_data : wp::game::description().data_directory;
    int timeout_seconds = argc > 2 ? std::atoi(argv[2]) : 0;

#ifdef __3DS__
    wp::log::write("boot", "application region %lu KB, %lu KB free, heap %lu KB, linear %lu KB free, guest memory %lu KB",
                   static_cast<unsigned long>(osGetMemRegionSize(MEMREGION_APPLICATION) >> 10),
                   static_cast<unsigned long>(osGetMemRegionFree(MEMREGION_APPLICATION) >> 10), static_cast<unsigned long>(__ctru_heap_size >> 10),
                   static_cast<unsigned long>(linearSpaceFree() >> 10), static_cast<unsigned long>(wp::kMemorySize >> 10));
    u32 guest = 0;
    if (R_SUCCEEDED(svcControlMemory(&guest, wp::kGuestBase, 0, (wp::kMemorySize + 0xFFFu) & ~0xFFFu, MEMOP_ALLOC, static_cast<MemPerm>(MEMPERM_READ | MEMPERM_WRITE))) && guest == wp::kGuestBase) {
        wp::g_memory = reinterpret_cast<uint8_t*>(guest);
    }
    if (wp::g_memory) {
        std::memset(wp::g_memory, 0, wp::kMemorySize);
    }
#else
    wp::g_memory = static_cast<uint8_t*>(std::calloc(wp::kMemorySize, 1));
#endif
    if (!wp::g_memory) {
        std::fprintf(stderr, "cannot allocate guest memory (%lu KB)\n", static_cast<unsigned long>(wp::kMemorySize >> 10));
        return 1;
    }
    uint32_t entry = 0;
    if (!wp::load_dol(extracted + "/sys/main.dol", entry)) {
        std::fprintf(stderr, "cannot load %s/sys/main.dol\n", extracted.c_str());
        return 1;
    }
    if (!wp::init_boot_memory(extracted)) {
        std::fprintf(stderr, "cannot read boot files in %s/sys\n", extracted.c_str());
        return 1;
    }

    std::string nand_root = argc > 3 ? argv[3] : wp::game::description().nand_directory;
    if (!wp::nand::mount(nand_root)) {
        std::fprintf(stderr, "cannot prepare the virtual NAND in %s\n", nand_root.c_str());
        return 1;
    }
    wp::exi::mount((std::filesystem::path(nand_root).lexically_normal().parent_path() / "sram.bin").string());
    if (!wp::disc::mount(extracted)) {
        std::fprintf(stderr, "cannot read the disc layout in %s\n", extracted.c_str());
        return 1;
    }

    if (const char* watch = std::getenv("WP_WATCH")) {
        wp::start_watch(static_cast<uint32_t>(std::strtoul(watch, nullptr, 16)));
    }
    if (std::getenv("WP_PROFILE")) {
        wp::start_profiler();
    }
    if (timeout_seconds > 0) {
        std::thread([timeout_seconds] {
            std::this_thread::sleep_for(std::chrono::seconds(timeout_seconds));
            std::fprintf(stderr, "no progress after %d seconds\n", timeout_seconds);
            wp::print_call_stack();
            wp::print_thread_stacks();
            wp::print_guest_threads();
            wp::ipc::report();
            wp::print_profile();
            wp::play_time::save();
            wp::log::flush();
            std::_Exit(3);
        }).detach();
    }

    wp::video::start();
    std::thread([] {
        constexpr auto kStall = std::chrono::seconds(15);
        wp::StallWatch watch(kStall);
        while (true) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
            if (watch.update(wp::gx::frames_drawn(), wp::options::menu_open(), std::chrono::steady_clock::now())) {
                wp::log::write("hang", "the game has drawn no frame for %d seconds", static_cast<int>(kStall.count()));
                wp::print_guest_threads();
                wp::ipc::report();
                wp::host_stacks::print();
            }
        }
    }).detach();
    if (!std::getenv("WP_HEADLESS")) {
        wp::discord::start();
        wp::update::start();
        wp::cloud::say_hello();
    }
    wp::Cpu cpu{};
    wp::init_threads(cpu);
    wp::gx::profile_current_thread(std::getenv("WP_PROFILE_CPU"));
    wp::call(cpu, entry);
    std::puts("entry returned");
    return 0;
}

#if defined(__ANDROID__) || defined(__3DS__)
void load_env_overrides() {
    std::ifstream overrides("game/env.txt");
    for (std::string line; std::getline(overrides, line);) {
        size_t equals = line.find('=');
        if (equals != std::string::npos) {
            setenv(line.substr(0, equals).c_str(), line.substr(equals + 1).c_str(), 1);
        }
    }
}
#endif

#ifdef __ANDROID__
void forward_output() {
    static int pipes[2];
    if (pipe(pipes) != 0) {
        return;
    }
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    std::setvbuf(stderr, nullptr, _IONBF, 0);
    dup2(pipes[1], 1);
    dup2(pipes[1], 2);
    std::thread([] {
        std::string line;
        char buffer[1024];
        ssize_t count = 0;
        while ((count = read(pipes[0], buffer, sizeof buffer)) > 0) {
            for (ssize_t i = 0; i < count; i++) {
                if (buffer[i] == '\n') {
                    __android_log_write(ANDROID_LOG_INFO, "WondersBeyond", line.c_str());
                    line.clear();
                } else {
                    line += buffer[i];
                }
            }
        }
    }).detach();
}

bool enter_android_folder() {
    const char* folder = SDL_GetAndroidExternalStoragePath();
    if (!folder) {
        folder = SDL_GetAndroidInternalStoragePath();
    }
    std::error_code error;
    if (folder) {
        std::filesystem::current_path(folder, error);
    }
    load_env_overrides();
    std::string data = wp::game::description().data_directory;
    if (std::filesystem::is_regular_file(data + "/sys/main.dol", error)) {
        return true;
    }
    std::filesystem::create_directories(data, error);
    std::string message = "The game files are missing from " + std::string(folder ? folder : "?") +
                          "/game/extracted.\n\nClose the game and open it again to choose your disc file.";
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "PokePark 2: Wonders Beyond", message.c_str(), nullptr);
    return false;
}
#endif

void enter_game_folder(const char* argument) {
    namespace fs = std::filesystem;
    std::error_code error;
    std::string marker = std::string(wp::game::description().data_directory) + "/sys/main.dol";
    if (fs::is_regular_file(marker, error)) {
        return;
    }
#ifdef _WIN32
    wchar_t module[MAX_PATH];
    DWORD length = GetModuleFileNameW(nullptr, module, MAX_PATH);
    fs::path program = length > 0 && length < MAX_PATH ? fs::path(module) : fs::path(argument);
#else
    fs::path program = fs::read_symlink("/proc/self/exe", error);
    if (error) {
        program = fs::absolute(argument, error);
    }
#endif
    fs::path folder = program.parent_path();
    for (int up = 0; up < 3 && !folder.empty(); up++) {
        if (fs::is_regular_file(folder / marker, error)) {
            fs::current_path(folder, error);
            return;
        }
        folder = folder.parent_path();
    }
}

#ifdef __3DS__
constexpr size_t kGameStack = size_t{2} << 20;
#else
constexpr size_t kGameStack = size_t{512} << 20;
#endif

int main(int argc, char** argv) {
    std::set_terminate(report_terminate);
#ifdef __3DS__
    osSetSpeedupEnable(true);
    setenv("WP_HEADLESS", "1", 1);
    setenv("WP_HLE_AUDIO", "1", 1);
    setenv("WP_ROOT", "sdmc:/pokepark2", 0);
    setenv("WP_LOG_FILE", "sdmc:/pokepark2/log.txt", 0);
#endif
#ifdef __ANDROID__
    forward_output();
    if (!enter_android_folder()) {
        return 1;
    }
#endif
    if (const char* root = std::getenv("WP_ROOT")) {
        std::error_code error;
        std::filesystem::current_path(root, error);
#ifdef __3DS__
        load_env_overrides();
#endif
    } else {
        enter_game_folder(argc > 0 ? argv[0] : "");
    }
#ifdef _WIN32
    if (!enter_second_game()) {
        return 1;
    }
#endif
    move_old_game_folder();
    use_default_log();
    if (const char* log_path = std::getenv("WP_LOG_FILE")) {
        wp::log::write("boot", "log started");
#ifdef __3DS__
        std::freopen("sdmc:/pokepark2/stderr.txt", "w", stderr);
#else
        std::freopen(log_path, "a", stderr);
#endif
        log_machine();
    }
    // Redirected stderr is fully buffered; a crash would lose the end of its report.
    std::setvbuf(stderr, nullptr, _IONBF, 0);
#ifdef _WIN32
    SetUnhandledExceptionFilter(report_crash);
    timeBeginPeriod(1);
    PROCESS_POWER_THROTTLING_STATE throttling{PROCESS_POWER_THROTTLING_CURRENT_VERSION,
                                              PROCESS_POWER_THROTTLING_EXECUTION_SPEED | PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION, 0};
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &throttling, sizeof(throttling));
    std::signal(SIGABRT, report_crash);
#ifdef WP_OPENGL
    wp::start_with_stack(size_t{512} << 20, [argc, argv] { std::exit(run(argc, argv)); });
    wp::video::serve_main_thread();
    return 0;
#else
    return run(argc, argv);
#endif
#else
    std::signal(SIGSEGV, report_crash);
    std::signal(SIGBUS, report_crash);
    std::signal(SIGILL, report_crash);
    std::signal(SIGFPE, report_crash);
    std::signal(SIGABRT, report_crash);
    wp::start_with_stack(kGameStack, [argc, argv] {
        wp::host_stacks::watch_current_thread("game");
        std::exit(run(argc, argv));
    });
    wp::video::serve_main_thread();
    return 0;
#endif
}
