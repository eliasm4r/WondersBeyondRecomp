#include "wp/settings.h"

#ifdef _WIN32
#include <windows.h>
#elif defined(WP_SDL_PLATFORM)
#include <SDL3/SDL_locale.h>
#include <SDL3/SDL_system.h>
#endif

#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <sstream>
#include <vector>

#include "wp/frame_pacing.h"
#include "wp/game.h"
#include "wp/keymap.h"
#include "wp/padmap.h"

namespace wp::settings {

namespace {

struct Option {
    std::string key;
    std::string fallback;
};

const Option kBaseOptions[] = {
    {"video.scale", "0"},
#ifdef __ANDROID__
    {"video.fps", "30"},
#else
    {"video.fps", "60"},
#endif
#ifdef __SWITCH2__
    {"video.switch2_defaults", "0"},
    {"video.switch_defaults", "2"},
#elif defined(__SWITCH__)
    {"video.switch_defaults", "1"},
#endif
    {"video.fullscreen", "0"},
    {"video.vsync", "0"},
    {"video.show_fps", "1"},
    {"video.smooth", "1"},
    {"video.effects", "0"},
    {"video.fx_grass", "1"},
    {"video.fx_flowers", "1"},
    {"video.fx_leaves", "1"},
    {"video.fx_shadows", "1"},
    {"video.fx_ground", "1"},
    {"video.fx_water", "1"},
    {"video.fx_sky", "1"},
    {"video.fx_haze", "1"},
    {"video.fx_life", "1"},
    {"video.hour", "game"},
    {"video.weather", "game"},
    {"video.frame_gen", "0"},
    {"video.anisotropy", "1"},
    {"video.brightness", "100"},
    {"video.contrast", "100"},
    {"video.saturation", "100"},
    {"video.gamma", "100"},
    {"video.copy_filter", "1"},
#ifdef __SWITCH2__
    {"video.sharp", "1"},
#else
    {"video.sharp", "0"},
#endif
    {"video.dump_textures", "0"},
    {"video.bug_recorder", "0"},
    {"video.gpu_vertices", "1"},
    {"video.keep_models", "1"},
    {"video.gpu_between", "1"},
    {"video.between_turns", "1"},
    {"video.custom_textures", "1"},
    {"input.gamepads", "1"},
    {"input.joycon_pairs", "1"},
    {"input.real_wiimotes", "1"},
    {"input.real_wiimote_mouse", "1"},
    {"input.wake_on_mouse", "1"},
    {"input.hide_cursor", "1"},
    {"input.player1_keyboard_only", "0"},
    {"input.ignored_gamepads", ""},
    {"input.gamepad_players", ""},
    {"input.rumble", "1"},
    {"input.bindings_version", "1"},
    {"input.stick_deadzone", "50"},
    {"camera.free", "1"},
    {"camera.mouse_speed", "100"},
    {"camera.stick_speed", "100"},
    {"camera.touch_speed", "100"},
    {"input.touch", "1"},
    {"input.touch_size", "100"},
    {"input.touch_opacity", "100"},
    {"input.phone_shake", "1"},
    {"camera.invert_y", "0"},
    {"system.interface_language", "en"},
    {"system.language", "auto"},
    {"system.pal60", "1"},
    {"system.widescreen", "1"},
#ifdef __ANDROID__
    {"video.aspect", "auto"},
#else
    {"video.aspect", "16:9"},
#endif
    {"game.text_speed", "1"},
    {"game.skip_movies", "1"},
    {"game.hard_mode", "0"},
    {"game.all_swim", "1"},
    {"game.button_icons", "1"},
    {"game.save_photos", "1"},
    {"cheats.berries", "100"},
    {"cheats.prices", "100"},
    {"cheats.chase_speed", "100"},
    {"cheats.damage_dealt", "100"},
    {"cheats.damage_taken", "100"},
    {"cheats.run_speed", "100"},
    {"cheats.jump", "100"},
    {"system.options_menu", "1"},
    {"system.menu_found", "0"},
    {"system.discord", "1"},
    {"system.check_updates", "1"},
    {"system.idle_sleep", "1"},
    {"audio.mute", "0"},
    {"audio.volume", "100"},
    {"audio.wiimote_speaker", "1"},
    {"saves.backups", "5"},
    {"online.name", "Player"},
    {"online.color", "auto"},
    {"online.hero", "save"},
    {"online.saved_hero", ""},
    {"online.address", ""},
    {"online.names", "1"},
    {"online.volume", "100"},
    {"overlay.show", "0"},
    {"overlay.level", "full"},
    {"overlay.corner", "top_left"},
};

const std::vector<Option>& options() {
    static const std::vector<Option> list = [] {
        std::vector<Option> result(std::begin(kBaseOptions), std::end(kBaseOptions));
        for (size_t i = 0; i < keymap::kActionCount; i++) {
            result.push_back({keymap::setting_key(i), keymap::local_defaults(i)});
        }
        for (size_t i = 0; i < padmap::kActionCount; i++) {
            result.push_back({padmap::setting_key(i), padmap::format_binding(padmap::default_binding(i, game::description().sideways_grip))});
        }
        std::string system = system_language();
        for (Option& option : result) {
            if (option.key == "system.interface_language" && (system == "fr" || system == "es" || system == "gl" || system == "de" || system == "it" || system == "nl" || system == "pt")) {
                option.fallback = system;
            }
        }
        return result;
    }();
    return list;
}

std::mutex g_mutex;
std::string g_path;
std::string g_snapshot;
std::map<std::string, std::string> g_values;
std::atomic<uint32_t> g_revision{1};

}

std::string system_language() {
#ifdef _WIN32
    switch (PRIMARYLANGID(GetUserDefaultUILanguage())) {
    case LANG_FRENCH:
        return "fr";
    case LANG_GERMAN:
        return "de";
    case LANG_SPANISH:
        return "es";
    case LANG_ITALIAN:
        return "it";
    case LANG_DUTCH:
        return "nl";
    case LANG_PORTUGUESE:
        return "pt";
    case LANG_GALICIAN:
        return "gl";
    default:
        return "en";
    }
#else
    std::string code;
#ifdef WP_SDL_PLATFORM
    int count = 0;
#ifdef __ANDROID__
    SDL_Locale** locales = SDL_GetAndroidJNIEnv() ? SDL_GetPreferredLocales(&count) : nullptr;
#else
    SDL_Locale** locales = SDL_GetPreferredLocales(&count);
#endif
    if (locales) {
        if (count > 0 && locales[0] && locales[0]->language) {
            code = locales[0]->language;
        }
        SDL_free(locales);
    }
#endif
    if (code.empty()) {
        const char* locale = std::getenv("LC_ALL");
        if (!locale || !*locale) {
            locale = std::getenv("LANG");
        }
        code = locale ? std::string(locale) : "";
    }
    return code.substr(0, 2);
#endif
}

namespace {

std::string fallback_of(const char* key) {
    for (const Option& option : options()) {
        if (option.key == key) {
            return option.fallback;
        }
    }
    return "";
}

std::string trimmed(const std::string& text) {
    size_t first = text.find_first_not_of(" \t\r");
    if (first == std::string::npos) {
        return "";
    }
    size_t last = text.find_last_not_of(" \t\r");
    return text.substr(first, last - first + 1);
}

void write_file() {
    if (g_path.empty()) {
        return;
    }
    std::ostringstream out;
    std::string section;
    for (const Option& option : options()) {
        const std::string& key = option.key;
        size_t dot = key.find('.');
        std::string group = key.substr(0, dot);
        if (group != section) {
            if (!section.empty()) {
                out << '\n';
            }
            out << '[' << group << "]\n";
            section = group;
        }
        out << key.substr(dot + 1) << '=' << g_values[key] << '\n';
    }
    std::filesystem::path temporary = std::filesystem::path(g_path).concat(".tmp");
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file << out.str();
        if (!file.flush()) {
            return;
        }
    }
    std::error_code error;
    std::filesystem::rename(temporary, g_path, error);
    if (!error) {
        g_snapshot = out.str();
    }
}

std::string file_text() {
    std::ifstream file(g_path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

void read_file() {
    g_snapshot = file_text();
    std::istringstream file(g_snapshot);
    std::string line;
    std::string section;
    while (std::getline(file, line)) {
        line = trimmed(line);
        if (line.empty() || line[0] == ';' || line[0] == '#') {
            continue;
        }
        if (line.front() == '[' && line.back() == ']') {
            section = trimmed(line.substr(1, line.size() - 2));
            continue;
        }
        size_t equals = line.find('=');
        if (equals == std::string::npos) {
            continue;
        }
        std::string key = section + "." + trimmed(line.substr(0, equals));
        if (g_values.count(key)) {
            g_values[key] = trimmed(line.substr(equals + 1));
        }
    }
}

std::string value_of(const char* key, const char* variable) {
    if (variable) {
        if (const char* setting = std::getenv(variable)) {
            return setting;
        }
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    auto it = g_values.find(key);
    return it != g_values.end() ? it->second : fallback_of(key);
}

void keep_phone_values() {
#ifdef __ANDROID__
    auto keep = [](const char* key, std::initializer_list<const char*> allowed, const char* otherwise) {
        std::string& value = g_values[key];
        for (const char* choice : allowed) {
            if (value == choice) {
                return;
            }
        }
        value = otherwise;
    };
    keep("video.scale", {"0", "1", "2", "3"}, "0");
    keep("video.fps", {"30", "60", "90", "120", "144", "165", "240"}, "30");
    keep("video.anisotropy", {"1", "2", "4"}, "1");
    keep("video.aspect", {"16:9", "21:9", "auto"}, "auto");
    g_values["video.dump_textures"] = "0";
    g_values["video.bug_recorder"] = "0";
    g_values["audio.wiimote_speaker"] = "0";
#endif
}

}

void load(const std::string& path) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_path = path;
    for (const Option& option : options()) {
        g_values[option.key] = option.fallback;
    }
    read_file();
    keep_phone_values();
#if defined(__SWITCH__) && !defined(__SWITCH2__)
    // Once: builds before 0.2 wrote 30 to the settings file, because their shaders were too slow for more. Someone who sets
    // 30 after this keeps it.
    if (g_values["video.switch_defaults"] != "3") {
        g_values["video.fps"] = "60";
        g_values["video.switch_defaults"] = "3";
    }
#endif
#ifdef __SWITCH2__
    // Once: the settings file may come from the Switch 1, which draws at 640x456 and 30 frames a second. In-between images
    // up to the screen's refresh rate, a picture 1920 wide, and the frame rate counter. Later changes in the menu stay.
    if (g_values["video.switch2_defaults"] == "0") {
        g_values["video.fps"] = "240";
        g_values["video.scale"] = "3";
        g_values["overlay.show"] = "1";
        g_values["overlay.level"] = "minimal";
        g_values["overlay.corner"] = "top_right";
        g_values["video.switch2_defaults"] = "1";
    }
    // Once: the first two builds set 3 for good, which the graphics card cannot hold at 60 frames a second handheld.
    // Automatic is 3 docked and 2 handheld.
    if (g_values["video.switch2_defaults"] == "1") {
        if (g_values["video.scale"] == "3") {
            g_values["video.scale"] = "0";
        }
        g_values["video.switch2_defaults"] = "2";
    }
    // Once: the automatic scale could drop to 2 in the dock, so that 3 had to be set by hand, which then also held handheld.
    if (g_values["video.switch2_defaults"] == "2") {
        if (g_values["video.scale"] == "3") {
            g_values["video.scale"] = "0";
        }
        g_values["video.switch2_defaults"] = "3";
    }
    // Once: the game blurs the finished picture up and down for televisions of its time. Without that it is sharper and
    // costs less. The setting used to take the blur out of the glow as well.
    if (g_values["video.switch2_defaults"] == "3") {
        g_values["video.copy_filter"] = "0";
        g_values["video.switch2_defaults"] = "4";
    }
#endif
#ifdef __SWITCH__
#ifdef __SWITCH2__
    g_values["video.fps"] = "240";
    g_values["video.copy_filter"] = "0";
    constexpr int highest_scale = 3;
#else
    g_values["video.fps"] = "60";
    g_values["video.copy_filter"] = "1";
    constexpr int highest_scale = 2;
#endif
    if (std::atoi(g_values["video.scale"].c_str()) > highest_scale) {
        g_values["video.scale"] = "0";
    }
    for (const auto& [key, value] : {std::pair<const char*, const char*>{"video.aspect", "16:9"}, {"system.widescreen", "1"}, {"video.smooth", "1"}, {"video.anisotropy", "1"}, {"video.dump_textures", "0"},
                                     {"input.gamepads", "1"}, {"game.save_photos", "0"}, {"audio.mute", "0"}, {"audio.wiimote_speaker", "1"}}) {
        g_values[key] = value;
    }
#endif
    write_file();
    g_revision++;
}

bool reload_if_changed() {
#ifdef __SWITCH__
    // Nothing else can edit the file while the game runs, and opening it on the SD card takes about 10 ms.
    return false;
#endif
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_path.empty()) {
        return false;
    }
    if (file_text() == g_snapshot) {
        return false;
    }
    read_file();
    g_revision++;
    return true;
}

bool flag(const char* key, const char* variable) {
    std::string value = value_of(key, variable);
    return !(value == "0" || value == "false" || value == "off" || value == "no");
}

int number(const char* key, const char* variable) {
    return std::atoi(value_of(key, variable).c_str());
}

std::string default_of(const char* key) {
    return fallback_of(key);
}

std::string text(const char* key, const char* variable) {
    return value_of(key, variable);
}

void store(const char* key, const std::string& value) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_values[key] = value;
    write_file();
    g_revision++;
}

std::vector<std::string> keys() {
    std::vector<std::string> result;
    for (const Option& option : kBaseOptions) {
        if (option.key != "input.ignored_gamepads" && option.key != "input.gamepad_players") {
            result.push_back(option.key);
        }
    }
    return result;
}

uint32_t revision() {
    return g_revision.load();
}

bool LiveFlag::operator()() const {
    uint64_t current = revision();
    uint64_t cached = cache_.load(std::memory_order_acquire);
    if ((cached >> 32) != current) {
        cached = (current << 32) | (flag(key_, variable_) ? 1u : 0u);
        cache_.store(cached, std::memory_order_release);
    }
    return (cached & 1) != 0;
}

int LiveNumber::operator()() const {
    uint64_t current = revision();
    uint64_t cached = cache_.load(std::memory_order_acquire);
    if ((cached >> 32) != current) {
        cached = (current << 32) | static_cast<uint32_t>(number(key_, variable_));
        cache_.store(cached, std::memory_order_release);
    }
    return static_cast<int>(static_cast<uint32_t>(cached));
}

uint32_t graphics_parts() {
    static const LiveNumber forced("", "WP_FX");
    static const LiveFlag flags[] = {{kGraphicsParts[0], nullptr}, {kGraphicsParts[1], nullptr}, {kGraphicsParts[2], nullptr}, {kGraphicsParts[3], nullptr}, {kGraphicsParts[4], nullptr}, {kGraphicsParts[5], nullptr}, {kGraphicsParts[6], nullptr}, {kGraphicsParts[7], nullptr}, {kGraphicsParts[8], nullptr}};
    if (std::getenv("WP_FX")) {
        return static_cast<uint32_t>(forced());
    }
    uint32_t parts = 0;
    for (size_t i = 0; i < std::size(flags); i++) {
        parts |= flags[i]() ? 1u << i : 0u;
    }
    return parts;
}

int generated_rate() {
#ifdef _WIN32
    constexpr int kScreenRate = 1;
    static const LiveNumber wanted("video.frame_gen", "WP_FRAME_GEN");
    int rate = wanted();
    return rate == kScreenRate ? std::max(pacing::display_hz(), 60) : std::max(rate, 0);
#else
    return 0;
#endif
}

int game_rate() {
    static const LiveNumber fps("video.fps", "WP_FPS");
    return generated_rate() > 0 ? 60 : fps();
}

int shown_rate() {
    int generated = generated_rate();
    return generated > 0 ? generated : game_rate();
}

}
