#include "wp/options.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <mutex>
#include <utility>

#include "wp/achievements.h"
#include "wp/auto_setup.h"
#include "wp/canvas.h"
#include "wp/cloud_sync.h"
#include "wp/color.h"
#include "wp/control_names.h"
#include "wp/frame_pacing.h"
#include "wp/free_camera.h"
#include "wp/game.h"
#include "wp/gamepad.h"
#include "wp/gx_render.h"
#include "wp/hd_textures.h"
#include "wp/keymap.h"
#include "wp/padmap.h"
#include "wp/photo_mode.h"
#include "wp/play_time.h"
#include "wp/ghosts.h"
#include "wp/online.h"
#include "wp/video.h"
#include "wp/save_cloud.h"
#include "wp/settings.h"
#include "wp/ui_text.h"
#include "wp/update_check.h"

namespace wp::options {

namespace {

constexpr const char* kLiveKeys[] = {
    "video.effects",        "video.frame_gen",      "video.scale",          "video.fps",            "video.fullscreen",      "video.copy_filter",  "video.vsync",
    "video.show_fps",       "video.smooth",         "video.anisotropy",      "input.gamepads",     "input.rumble",
    "input.stick_deadzone", "input.real_wiimote_mouse", "input.wake_on_mouse", "input.hide_cursor", "system.options_menu",
    "audio.mute",           "audio.volume",         "audio.wiimote_speaker", "saves.backups",      "system.interface_language", "system.discord",
    "overlay.show",         "overlay.level",        "overlay.corner",        "controls.device",    "stats.play_time",
    "video.brightness",     "video.contrast",       "video.saturation",      "video.gamma",        "video.colors_reset",
    "camera.free",          "camera.mouse_speed",   "camera.stick_speed",    "camera.invert_y",    "video.bug_recorder",
    "system.check_updates", "system.update",        "video.aspect",          "game.text_speed",
    "game.skip_movies",     "game.button_icons",    "game.hard_mode",    "game.all_swim",    "video.hd_textures",   "game.save_photos",     "cheats.berries",       "cheats.prices",        "cheats.chase_speed",   "cheats.damage_dealt",  "cheats.damage_taken",  "cheats.run_speed",     "cheats.jump",
    "cheats.unlock",        "cheats.need_save",     "cheats.warning",       "cheats.confirm",       "cheats.cancel",
    "video.hour",           "video.weather",
    "input.touch",          "input.touch_size",     "input.touch_opacity",   "input.phone_shake",  "camera.touch_speed",
};

struct Language {
    const char* code;
    const char* name;
};

constexpr Language kLanguages[] = {{"auto", nullptr}, {"en", "English"},  {"de", "Deutsch"},   {"fr", "Français"},
                                   {"es", "Español"}, {"it", "Italiano"}, {"nl", "Nederlands"}};

constexpr Language kInterfaceLanguages[] = {{"fr", "Français"}, {"en", "English"}, {"es", "Español"}, {"gl", "Galego"},
                                            {"de", "Deutsch"},  {"it", "Italiano"}, {"nl", "Nederlands"}, {"pt", "Português"}};

#ifdef __SWITCH2__
constexpr int kMaxScale = 3;
#elif defined(__SWITCH__)
constexpr int kMaxScale = 2;
#else
constexpr int kMaxScale = 6;
#endif
constexpr int kMaxPhoneScale = 3;

constexpr const char* kBackupCounts[] = {"0", "1", "3", "5", "10", "20"};

struct Slider {
    const char* key;
    int low;
    int high;
    int step;
};

constexpr Slider kSliders[] = {{"audio.volume", 0, 300, 5},
                               {"online.volume", 0, 100, 5},
                               {"input.stick_deadzone", 10, 90, 5},
                               {"camera.mouse_speed", 10, 300, 10},
                               {"camera.stick_speed", 10, 300, 10},
                               {"camera.touch_speed", 10, 300, 10},
                               {"input.touch_size", 50, 200, 10},
                               {"input.touch_opacity", 10, 100, 10},
                               {color::kBrightness.key, color::kBrightness.low, color::kBrightness.high, 5},
                               {color::kContrast.key, color::kContrast.low, color::kContrast.high, 5},
                               {color::kSaturation.key, color::kSaturation.low, color::kSaturation.high, 5},
                               {color::kGamma.key, color::kGamma.low, color::kGamma.high, 5}};

constexpr const char* kTabLabels[kTabCount] = {"tab.screen", "tab.game", "tab.sound", "tab.controls", "tab.language", "tab.advanced", "tab.cheats", "tab.saves", "tab.online", "tab.achievements"};

constexpr const char* kAchievementCount = "achievements.count";
constexpr const char* kAchievementPrefix = "ach.";
constexpr const char* kDevice = "controls.device";
constexpr const char* kPlayTime = "stats.play_time";
#ifdef __SWITCH__
constexpr bool kConsole = true;
#else
constexpr bool kConsole = false;
#endif
#ifdef __ANDROID__
constexpr bool kPhone = true;
constexpr const char* kDeviceNames[] = {"touch", "gamepad"};
#else
constexpr bool kPhone = false;
constexpr const char* kDeviceNames[] = {"keyboard", "gamepad"};
#endif

// Only the Direct3D 11 renderer generates frames so far.
#ifdef _WIN32
constexpr bool kDirect3d = true;
#else
constexpr bool kDirect3d = false;
#endif

bool between_images() {
    return pacing::kInBetweenImages && ((!kPhone && !kConsole) || std::strcmp(gx::render::api_name(), "Vulkan") == 0);
}

constexpr const char* kResetKeys = "keys.reset";
constexpr const char* kResetPad = "pad.reset";
constexpr const char* kResetColors = "video.colors_reset";
constexpr const char* kPickEffects = "video.effects_parts";
constexpr const char* kAutoSetup = "video.auto_setup";
constexpr const char* kFlyCamera = "cheats.fly_camera";
constexpr const char* kPhotoMode = "game.photo_mode";
constexpr const char* kUpdate = "system.update";

constexpr const char* kCloudStatus = "saves.cloud_status";
constexpr const char* kCloudCreate = "saves.cloud_create";
constexpr const char* kCloudEnter = "saves.cloud_enter";
constexpr const char* kCloudCode = "saves.cloud_code";
constexpr const char* kCloudAdd = "saves.cloud_add";
constexpr const char* kCloudErase = "saves.cloud_erase";
constexpr const char* kCloudCancel = "saves.cloud_cancel";
constexpr const char* kCloudKeepHere = "saves.cloud_keep_here";
constexpr const char* kCloudKeepOther = "saves.cloud_keep_other";
constexpr const char* kCloudOff = "saves.cloud_off";
constexpr size_t kCloudCodeLength = 10;

bool g_code_entry = false;
std::string g_code_typed;
size_t g_code_letter = 0;
bool g_code_picking = false;
bool g_keyboard_wanted = false;

bool help_about_computer(const std::string& key) {
    for (const char* entry : {"video.scale", "camera.free", "overlay.show", "overlay.corner", "system.interface_language", "system.language", kPlayTime, kUpdate}) {
        if (key == entry) {
            return true;
        }
    }
    return false;
}

std::vector<std::string> cloud_keys() {
    if (g_code_entry) {
        return {kCloudCode, kCloudAdd, kCloudErase, kCloudCancel};
    }
    if (cloud::code().empty()) {
        return {kCloudStatus, kCloudCreate, kCloudEnter};
    }
    if (cloud::status() == cloud::Status::Conflict) {
        return {kCloudStatus, kCloudKeepHere, kCloudKeepOther, kCloudOff};
    }
    return {kCloudStatus, kCloudOff};
}

std::string cloud_status_text() {
    const char* state = "saves.cloud.off";
    switch (cloud::status()) {
    case cloud::Status::Off:
        break;
    case cloud::Status::Working:
        state = "saves.cloud.working";
        break;
    case cloud::Status::Synced:
        state = "saves.cloud.synced";
        break;
    case cloud::Status::Offline:
        state = "saves.cloud.offline";
        break;
    case cloud::Status::Restart:
        state = "saves.cloud.restart";
        break;
    case cloud::Status::Conflict:
        state = "saves.cloud.conflict";
        break;
    case cloud::Status::Unknown:
        state = "saves.cloud.unknown";
        break;
    case cloud::Status::Error:
        state = "saves.cloud.error";
        break;
    }
    std::string code = cloud::code();
    return code.empty() ? ui::label(state) : cloud::shown_code(code) + " - " + ui::label(state);
}

std::string code_entry_text() {
    std::string shown = g_code_typed;
    if (shown.size() < kCloudCodeLength && g_code_picking) {
        shown.push_back(cloud::code_letters()[g_code_letter]);
    }
    shown.append(kCloudCodeLength - shown.size(), '_');
    return cloud::shown_code(shown);
}

void close_code_entry() {
    g_code_entry = false;
    g_code_picking = false;
    g_code_typed.clear();
}

void add_code_character(char character) {
    g_code_typed.push_back(character);
    if (g_code_typed.size() == kCloudCodeLength) {
        std::string code = g_code_typed;
        close_code_entry();
        cloud::link(code);
    }
}

constexpr const char* kCheatsUnlock = "cheats.unlock";
constexpr const char* kCheatsWarning = "cheats.warning";
constexpr const char* kCheatsNeedSave = "cheats.need_save";
constexpr const char* kCheatsConfirm = "cheats.confirm";
constexpr const char* kCheatsCancel = "cheats.cancel";
constexpr const char* kCheatKeys[] = {"cheats.run_speed", "cheats.jump", "cheats.damage_dealt", "cheats.damage_taken", "cheats.berries", "cheats.prices", "cheats.chase_speed"};

enum class CheatStep { Closed, Asking, Open };
CheatStep g_cheat_step = CheatStep::Closed;

bool cheats_open() {
    if (g_cheat_step == CheatStep::Open || achievements::locked()) {
        return true;
    }
    for (const char* key : kCheatKeys) {
        if (settings::text(key, nullptr) != "100") {
            return true;
        }
    }
    return false;
}

std::vector<std::string> cheat_keys() {
    std::vector<std::string> keys;
    if (!kPhone && !kConsole) {
        keys.push_back(kFlyCamera);
    }
    if (cheats_open()) {
        keys.insert(keys.end(), std::begin(kCheatKeys), std::end(kCheatKeys));
    } else if (!achievements::playing()) {
        keys.push_back(kCheatsNeedSave);
    } else if (g_cheat_step == CheatStep::Asking) {
        return {kCheatsConfirm, kCheatsCancel};
    } else {
        keys.push_back(kCheatsUnlock);
    }
    return keys;
}

bool cheats_action(const std::string& key, Action action) {
    if (action != Action::Accept || (key != kCheatsUnlock && key != kCheatsConfirm && key != kCheatsCancel)) {
        return false;
    }
    g_cheat_step = key == kCheatsUnlock ? CheatStep::Asking : key == kCheatsConfirm ? CheatStep::Open : CheatStep::Closed;
    return true;
}

bool cloud_action(const std::string& key, Action action) {
    if (key == kCloudCode) {
        size_t letters = std::strlen(cloud::code_letters());
        if (action == Action::Previous || action == Action::Next) {
            if (g_code_picking) {
                g_code_letter = (g_code_letter + (action == Action::Next ? 1 : letters - 1)) % letters;
            }
            g_code_picking = true;
            return true;
        }
    }
    if (action != Action::Accept) {
        return false;
    }
    if (key == kCloudCode && !g_code_picking) {
        g_keyboard_wanted = true;
    } else if (key == kCloudCode || key == kCloudAdd) {
        g_code_picking = true;
        add_code_character(cloud::code_letters()[g_code_letter]);
    } else if (key == kCloudErase) {
        if (!g_code_typed.empty()) {
            g_code_typed.pop_back();
        }
    } else if (key == kCloudCancel) {
        close_code_entry();
    } else if (key == kCloudEnter) {
        close_code_entry();
        g_code_entry = true;
        g_code_letter = 0;
        g_keyboard_wanted = true;
    } else if (key == kCloudCreate) {
        cloud::create();
    } else if (key == kCloudKeepHere) {
        cloud::keep_here();
    } else if (key == kCloudKeepOther) {
        cloud::keep_other();
    } else if (key == kCloudOff) {
        cloud::disconnect();
    } else {
        return false;
    }
    return true;
}

constexpr const char* kOnlineStatus = "online.status";
constexpr const char* kOnlineName = "online.name";
constexpr const char* kOnlineAddress = "online.address";
constexpr const char* kOnlineCode = "online.code";
constexpr const char* kOnlineLocal = "online.local";
constexpr const char* kOnlineHost = "online.host";
constexpr const char* kOnlineJoin = "online.join";
constexpr const char* kOnlineLeave = "online.leave";
constexpr const char* kOnlineCopy = "online.copy";
constexpr const char* kOnlinePlayers = "online.players";
constexpr const char* kOnlineNames = "online.names";
constexpr const char* kOnlineVolume = "online.volume";
constexpr const char* kOnlineColor = "online.color";
constexpr const char* kOnlineHero = "online.hero";
constexpr size_t kNameLength = 12;
constexpr size_t kAddressLength = 15;

const char* g_field = nullptr;
std::string g_field_text;
size_t g_field_letter = 0;
bool g_field_picking = false;
std::string g_copied_code;

void close_field();

const char* field_letters() {
    return g_field == kOnlineAddress ? "0123456789ABCDEFGHJKMNPQRSTVWXYZ." : "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
}

size_t field_limit() {
    return g_field == kOnlineAddress ? kAddressLength : kNameLength;
}

std::vector<std::string> online_keys() {
    std::vector<std::string> keys = {kOnlineStatus};
    if (online::running()) {
        if (g_field) {
            close_field();
        }
        if (online::state() != online::State::Joined && !online::room_code().empty()) {
            keys.push_back(kOnlineCode);
            keys.push_back(kOnlineCopy);
        }
        if (online::state() == online::State::Hosting) {
            keys.push_back(kOnlineLocal);
        }
        keys.push_back(kOnlinePlayers);
        keys.push_back(kOnlineLeave);
    } else {
        keys.insert(keys.end(), {kOnlineName, kOnlineAddress, kOnlineHost, kOnlineJoin});
    }
    keys.push_back(kOnlineColor);
    keys.push_back(kOnlineHero);
    keys.push_back(kOnlineNames);
    keys.push_back(kOnlineVolume);
    return keys;
}

std::string online_status_text() {
    size_t others = online::others();
    switch (online::state()) {
    case online::State::Off:
        return ui::label("online.state.off");
    case online::State::Connecting:
        return ui::label("online.state.connecting");
    case online::State::Failed:
        switch (online::problem()) {
        case online::Problem::NoInternet:
            return ui::label("online.state.no_internet");
        case online::Problem::NoRoom:
            return ui::label("online.state.no_room");
        case online::Problem::Full:
            return ui::label("online.state.full");
        case online::Problem::Blocked:
            return ui::label("online.state.blocked");
        case online::Problem::Version:
            return std::string(ui::label("online.state.version")) + " (" + online::other_version() + ")";
        case online::Problem::HostLeft:
            return ui::label("online.state.host_left");
        case online::Problem::Lost:
            return ui::label("online.state.lost");
        default:
            return ui::label("online.state.failed");
        }
    case online::State::Hosting:
        if (others == 0) {
            return ui::label(online::room_code().empty() ? "online.state.local_only" : "online.state.waiting");
        }
        break;
    case online::State::Joined:
        if (online::reconnecting()) {
            return ui::label("online.state.reconnecting");
        }
        if (others == 0) {
            return ui::label("online.state.searching");
        }
        break;
    }
    return std::to_string(others + 1) + " " + ui::label("online.state.players");
}

std::string field_text() {
    std::string shown = g_field_text;
    if (shown.size() < field_limit() && g_field_picking) {
        shown.push_back(field_letters()[g_field_letter]);
    }
    return shown + "_";
}

void close_field() {
    g_field = nullptr;
    g_field_picking = false;
    g_field_text.clear();
}

void add_field_character(char character) {
    if (g_field_text.size() < field_limit()) {
        g_field_text.push_back(character);
    }
}

void commit_field() {
    if (g_field == kOnlineAddress && !online::valid_address(g_field_text) && !online::valid_code(online::clean_code(g_field_text))) {
        return;
    }
    if (!g_field_text.empty()) {
        settings::store(g_field, g_field_text);
    }
    close_field();
}

void leave_field() {
    commit_field();
    if (g_field) {
        close_field();
    }
}

bool online_action(const std::string& key, Action action) {
    if (g_field && key == g_field) {
        if (action == Action::Previous || action == Action::Next) {
            size_t letters = std::strlen(field_letters());
            if (g_field_picking) {
                g_field_letter = (g_field_letter + (action == Action::Next ? 1 : letters - 1)) % letters;
            }
            g_field_picking = true;
        } else if (g_field_picking) {
            add_field_character(field_letters()[g_field_letter]);
        } else {
            g_keyboard_wanted = true;
        }
        return true;
    }
    if (action != Action::Accept) {
        return false;
    }
    if (key == kOnlineName || key == kOnlineAddress) {
        close_field();
        g_field = key == kOnlineName ? kOnlineName : kOnlineAddress;
        g_field_text = g_field == kOnlineName ? settings::text(g_field, nullptr) : "";
        g_field_letter = 0;
        g_keyboard_wanted = true;
    } else if (key == kOnlineHost) {
        online::set_synced(false);
        online::host(settings::text(kOnlineName, nullptr));
    } else if (key == kOnlineJoin) {
        std::string target = settings::text(kOnlineAddress, nullptr);
        if (target.empty()) {
            g_field = kOnlineAddress;
            g_field_text.clear();
            g_field_letter = 0;
            g_keyboard_wanted = true;
        } else {
            online::set_synced(false);
            online::join(target, settings::text(kOnlineName, nullptr));
        }
    } else if (key == kOnlineLeave) {
        online::leave();
    } else if (key == kOnlineCopy) {
        g_copied_code = online::room_code();
        video::set_clipboard(g_copied_code);
    } else if (key == kOnlinePlayers) {
        ghosts::toggle_list();
    } else {
        return false;
    }
    return true;
}

constexpr const char* kHdTextures = "video.hd_textures";

constexpr int kRowHeight = 52;
constexpr int kAchievementHeight = 74;
constexpr int kTotalHeight = 84;
constexpr int kSectionHeight = 44;
constexpr float kLeastListHeight = 798.0f;
constexpr size_t kLongestSearch = 40;

bool g_searching = false;
bool g_picking_effects = false;
bool g_search_letter = false;
std::string g_search;
// How much of the list fits, in the sizes of the 1080 lines picture.
float g_list_height = kLeastListHeight;

void clear_search() {
    g_searching = false;
    g_search.clear();
}

void erase_last(std::string& text) {
    while (!text.empty() && (static_cast<unsigned char>(text.back()) & 0xC0) == 0x80) {
        text.pop_back();
    }
    if (!text.empty()) {
        text.pop_back();
    }
}

// Lower case without accents, to compare what was typed with the labels.
std::string plain(const std::string& text) {
    constexpr const char* kLatin = "aaaaaaaceeeeiiiidnooooo/ouuuuypsaaaaaaaceeeeiiiidnooooo/ouuuuypy";
    std::string result;
    for (char32_t letter : canvas::decode(text)) {
        if (letter < 0x80) {
            result.push_back(static_cast<char>(std::tolower(static_cast<int>(letter))));
        } else if (letter >= 0xC0 && letter <= 0xFF) {
            result.push_back(kLatin[letter - 0xC0]);
        } else {
            result.push_back(letter == 0x2019 ? '\'' : ' ');
        }
    }
    return result;
}

const char* label_of(const std::string& key) {
    std::string name = key.rfind("pad.", 0) == 0 && key != kResetPad ? "keys." + key.substr(4) : key;
    return ui::label(name.c_str());
}

const char* section_of(size_t tab, const std::string& key) {
    auto any = [&](std::initializer_list<const char*> names) { return std::any_of(names.begin(), names.end(), [&](const char* name) { return key == name; }); };
    if (tab == 0) {
        return key == kAutoSetup || key == "video.effects" || key == kPickEffects || key == "video.hour" || key == "video.weather" || key.rfind("video.fx_", 0) == 0 ? "section.graphics"
               : any({"video.fps", "video.frame_gen", "video.vsync"})      ? "section.smoothness"
               : any({color::kBrightness.key, color::kContrast.key, color::kSaturation.key, color::kGamma.key, kResetColors}) ? "section.colors"
                                                                           : "section.image";
    }
    if (tab == 3 && (key.rfind("keys.", 0) == 0 || key.rfind("pad.", 0) == 0)) {
        return "section.buttons";
    }
    if (tab == 5) {
        return any({"video.custom_textures", kHdTextures, "video.dump_textures"}) ? "section.textures" : any({"system.check_updates", kUpdate}) ? "section.version" : "";
    }
    return "";
}

struct Found {
    std::string key;
    size_t tab;
};

std::vector<Found> search_results(Device device) {
    std::vector<Found> found;
    std::string wanted = plain(g_search);
    for (size_t tab = 0; tab + 1 < kTabCount; tab++) {
        if (!tab_shown(tab)) {
            continue;
        }
        for (const std::string& key : tab_keys(tab, device)) {
            bool dialog = key == kCheatsUnlock || key == kCheatsConfirm || key == kCheatsCancel || key == kCheatsNeedSave || key == kDevice;
            if (!dialog && plain(label_of(key)).find(wanted) != std::string::npos) {
                found.push_back({key, tab});
            }
        }
    }
    return found;
}

// The title above each row, empty for the rows that continue a group.
std::vector<std::string> sections(size_t tab, Device device, const std::vector<std::string>& keys) {
    std::vector<std::string> titles(keys.size());
    std::string last;
    std::vector<Found> found = g_search.empty() ? std::vector<Found>{} : search_results(device);
    for (size_t i = 0; i < keys.size(); i++) {
        std::string title = i < found.size() ? kTabLabels[found[i].tab] : section_of(tab, keys[i]);
        if (title != last && !title.empty()) {
            titles[i] = ui::label(title.c_str());
        }
        last = title;
    }
    return titles;
}

int height_of(const std::string& key) {
    return key == kAchievementCount ? kTotalHeight : key.rfind(kAchievementPrefix, 0) == 0 ? kAchievementHeight : kRowHeight;
}

// The height of each row with the title above it.
std::vector<int> heights(size_t tab, Device device, const std::vector<std::string>& keys) {
    std::vector<std::string> titles = sections(tab, device, keys);
    std::vector<int> result;
    for (size_t i = 0; i < keys.size(); i++) {
        result.push_back(height_of(keys[i]) + (titles[i].empty() ? 0 : kSectionHeight));
    }
    return result;
}

const Slider* slider_of(const std::string& key) {
    for (const Slider& slider : kSliders) {
        if (key == slider.key) {
            return &slider;
        }
    }
    return nullptr;
}

bool starts_with(const std::string& text, const char* prefix) {
    return text.compare(0, std::strlen(prefix), prefix) == 0;
}

size_t pad_action(const std::string& key) {
    for (size_t i = 0; i < padmap::kActionCount; i++) {
        if (key == padmap::setting_key(i)) {
            return i;
        }
    }
    return padmap::kActionCount;
}

bool known(const std::string& key) {
    std::vector<std::string> all = settings::keys();
    return std::find(all.begin(), all.end(), key) != all.end();
}

std::string update_text() {
    std::string text = update::version();
    switch (update::state()) {
    case update::State::Checking:
        return text + " \xC2\xB7 " + ui::label("menu.update.checking");
    case update::State::Current:
        return text + " \xC2\xB7 " + ui::label("menu.update.current");
    case update::State::Newer:
        return text + " \xC2\xB7 " + update::latest() + " " + ui::label("menu.update.newer");
    case update::State::Failed:
        return text + " \xC2\xB7 " + ui::label("menu.update.failed");
    default:
        return text;
    }
}

std::string hd_text() {
    hd_textures::Progress now = hd_textures::progress();
    switch (now.state) {
    case hd_textures::State::Reading:
        return ui::label("menu.hd.reading");
    case hd_textures::State::Downloading:
        return ui::label("menu.hd.downloading");
    case hd_textures::State::Enlarging:
        return now.total ? std::to_string(now.done) + " / " + std::to_string(now.total) : ui::label("menu.hd.enlarging");
    case hd_textures::State::Retrying:
        return std::string(ui::label("menu.hd.again")) + " " + std::to_string(now.done) + " / " + std::to_string(now.total);
    case hd_textures::State::Checking:
        return std::string(ui::label("menu.hd.check")) + " " + std::to_string(now.done) + " / " + std::to_string(now.total);
    case hd_textures::State::Done:
        return ui::label("menu.hd.done");
    case hd_textures::State::Failed:
        return ui::label("menu.hd.failed");
    default:
        return ui::label("menu.hd.start");
    }
}

std::string hd_help() {
    hd_textures::Progress now = hd_textures::progress();
    if (now.state == hd_textures::State::Idle) {
        return "";
    }
    std::vector<std::string> lines = hd_textures::describe(now);
    std::string dot = " \xC2\xB7 ";
    std::string text;
    for (const std::string& line : lines) {
        std::string part = text.empty() && line.find(dot) != std::string::npos ? line.substr(line.find(dot) + dot.size()) : line;
        text += (text.empty() ? "" : dot) + part;
    }
    return text;
}

bool enabled_text(const std::string& value) {
    return !(value == "0" || value == "false" || value == "off" || value == "no");
}

std::mutex g_overlay_mutex;
Image g_overlay;
bool g_overlay_visible = false;
uint64_t g_overlay_version = 0;

}

const char* tab_label(size_t tab) {
    return ui::label(kTabLabels[tab < kTabCount ? tab : 0]);
}

size_t tab_of(const char* label_key) {
    for (size_t tab = 0; tab < kTabCount; tab++) {
        if (std::strcmp(kTabLabels[tab], label_key) == 0) {
            return tab;
        }
    }
    return 0;
}

/// On a Mac they need the other renderer, which the next start picks.
bool effects_offered() {
#if defined(__APPLE__) && defined(WP_VULKAN)
    return true;
#else
    return gx::render::has_effects();
#endif
}

std::vector<std::string> tab_keys(size_t tab, Device device) {
    switch (tab) {
    case 0: {
        if (kConsole) {
            return {"video.scale", color::kBrightness.key, color::kContrast.key, color::kSaturation.key, color::kGamma.key, kResetColors};
        }
        std::vector<std::string> keys = {"video.scale",      "video.fullscreen", "video.aspect", "system.widescreen", "video.smooth", "video.anisotropy", "video.copy_filter", "video.fps", "video.vsync",
                                         color::kBrightness.key, color::kContrast.key, color::kSaturation.key, color::kGamma.key, kResetColors};
        if (kPhone) {
            for (const char* unused : {"video.fullscreen", "video.vsync"}) {
                keys.erase(std::find(keys.begin(), keys.end(), unused));
            }
        }
        if (effects_offered()) {
            if (gx::render::has_effects() && settings::number("video.effects", nullptr) != 0) {
                keys.insert(keys.begin(), {"video.hour", "video.weather"});
                if (g_picking_effects || !g_search.empty()) {
                    keys.insert(keys.begin(), std::begin(settings::kGraphicsParts), std::end(settings::kGraphicsParts));
                }
                keys.insert(keys.begin(), kPickEffects);
            }
            keys.insert(keys.begin(), "video.effects");
        }
        if (kDirect3d) {
            keys.insert(std::find(keys.begin(), keys.end(), "video.fps") + 1, "video.frame_gen");
        }
        keys.insert(keys.begin(), kAutoSetup);
        return keys;
    }
    case 1: {
        std::vector<std::string> keys = {kPhotoMode, "game.text_speed", "game.skip_movies", "game.button_icons", "game.save_photos", "game.hard_mode", "game.all_swim", "system.discord", kPlayTime};
        if (kPhone || kConsole) {
            keys.erase(std::find(keys.begin(), keys.end(), "system.discord"));
        }
        if (kConsole) {
            keys.erase(std::find(keys.begin(), keys.end(), "game.save_photos"));
            keys.erase(keys.begin());
        }
        return keys;
    }
    case 2:
        if (kConsole) {
            return {"audio.volume"};
        }
        if (kPhone) {
            return {"audio.volume", "audio.mute"};
        }
        return {"audio.volume", "audio.mute", "audio.wiimote_speaker"};
    case 3: {
        if (kConsole) {
            std::vector<std::string> keys = {"camera.free", "camera.stick_speed", "camera.invert_y", "input.stick_deadzone"};
            for (size_t i = 0; i < padmap::kActionCount; i++) {
                keys.push_back(padmap::setting_key(i));
            }
            keys.push_back(kResetPad);
            return keys;
        }
        if (device == Device::Keyboard && kPhone) {
            return {kDevice, "input.touch", "input.touch_size", "input.touch_opacity", "input.phone_shake", "camera.free", "camera.touch_speed", "camera.invert_y"};
        }
        if (device == Device::Keyboard) {
            std::vector<std::string> keys = {kDevice, "camera.free", "camera.mouse_speed", "camera.invert_y", "input.hide_cursor"};
            for (size_t i = 0; i < keymap::kActionCount; i++) {
                keys.push_back(keymap::setting_key(i));
            }
            keys.push_back(kResetKeys);
            return keys;
        }
        std::vector<std::string> keys = {kDevice, "camera.free", "camera.stick_speed", "camera.invert_y", "input.gamepads", "input.rumble", "input.stick_deadzone"};
        for (size_t i = 0; i < padmap::kActionCount; i++) {
            keys.push_back(padmap::setting_key(i));
        }
        keys.push_back(kResetPad);
        return keys;
    }
    case 4:
        return {"system.interface_language", "system.language"};
    case 5: {
        if (kConsole) {
            return {"overlay.show", "overlay.level", "overlay.corner", kUpdate};
        }
        std::vector<std::string> keys = {"overlay.show", "overlay.level", "overlay.corner", "video.show_fps"};
        if (!kPhone) {
            keys.push_back("video.bug_recorder");
        }
        keys.push_back("video.custom_textures");
        if (hd_textures::available()) {
            keys.push_back(kHdTextures);
        }
        if (!kPhone) {
            keys.push_back("video.dump_textures");
        }
        if (update::available()) {
            keys.push_back("system.check_updates");
        }
        if (!kPhone) {
            keys.push_back(kUpdate);
        }
        return keys;
    }
    case 6:
        return cheat_keys();
    case 7: {
        std::vector<std::string> keys = cloud_keys();
        keys.push_back("saves.backups");
        return keys;
    }
    case 8:
        return online_keys();
    case 9: {
        std::vector<achievements::State> states = achievements::states();
        auto share = [](const achievements::State& state) { return state.goal > 0 ? static_cast<double>(state.progress) / state.goal : 0.0; };
        std::stable_sort(states.begin(), states.end(), [&](const achievements::State& a, const achievements::State& b) {
            if (a.earned != b.earned) {
                return a.earned;
            }
            if (a.earned) {
                return a.fresh != b.fresh ? a.fresh : a.unlocked_at > b.unlocked_at;
            }
            return share(a) > share(b);
        });
        std::vector<std::string> keys = {kAchievementCount};
        for (const achievements::State& state : states) {
            keys.push_back(kAchievementPrefix + state.name);
        }
        return keys;
    }
    default:
        return {};
    }
}

Kind kind(const std::string& key) {
    if (key == kResetKeys || key == kResetPad || key == kResetColors || key == kPickEffects || key == kAutoSetup || key == kPhotoMode || key == kHdTextures || key == kFlyCamera || key == kCheatsUnlock || key == kCheatsConfirm || key == kCheatsCancel || key == kCloudCreate || key == kCloudEnter ||
        key == kCloudAdd || key == kCloudErase || key == kCloudCancel || key == kCloudKeepHere || key == kCloudKeepOther || key == kCloudOff || key == kOnlineName ||
        key == kOnlineAddress || key == kOnlineHost || key == kOnlineJoin || key == kOnlineLeave || key == kOnlineCopy || key == kOnlinePlayers) {
        return Kind::Button;
    }
    if (key == kAchievementCount || key == kCheatsWarning || key == kCheatsNeedSave || starts_with(key, kAchievementPrefix) || key == kPlayTime || key == kUpdate || key == kCloudStatus || key == kOnlineStatus || key == kOnlineCode || key == kOnlineLocal || key == kCloudCode || (key == "video.fps" && settings::generated_rate() > 0)) {
        return Kind::Info;
    }
    if (starts_with(key, "keys.")) {
        return Kind::Key;
    }
    if (starts_with(key, "pad.")) {
        return Kind::Pad;
    }
    if (slider_of(key)) {
        return Kind::Slider;
    }
    if (key == kOnlineColor) {
        return Kind::Swatches;
    }
    std::vector<std::string> options = choices(key);
    return options.size() == 2 && options[0] == "0" && options[1] == "1" ? Kind::Toggle : Kind::Choice;
}

bool live(const std::string& key) {
    if (key == "video.effects") {
        return gx::render::has_effects() || settings::number("video.effects", nullptr) == 0;
    }
    if (starts_with(key, "keys.") || starts_with(key, "pad.") || starts_with(key, "online.") || starts_with(key, "video.fx_") || key == kPickEffects || key == kAutoSetup || key == kPhotoMode || starts_with(key, kAchievementPrefix) || key == kAchievementCount) {
        return true;
    }
    for (const char* entry : kLiveKeys) {
        if (key == entry) {
            return true;
        }
    }
    return false;
}

std::vector<std::string> choices(const std::string& key) {
    if (key == "video.scale") {
        std::vector<std::string> scales;
#ifdef __SWITCH2__
        // Automatic changes with docking here, so it is a choice of its own.
        scales.push_back("0");
        for (int scale = 1; scale <= kMaxScale; scale++) {
            scales.push_back(std::to_string(scale));
        }
        return scales;
#endif
        for (int scale = 1; scale <= (kPhone ? kMaxPhoneScale : kMaxScale); scale++) {
            scales.push_back(scale == gx::render::auto_scale() ? "0" : std::to_string(scale));
        }
        return scales;
    }
    if (key == "video.fps") {
        if (kPhone) {
            std::vector<std::string> rates = {"30", "60"};
            int highest = pacing::highest_hz();
            if (between_images()) {
                for (int rate : {90, 120, 144, 165, 240}) {
                    if (pacing::interpolation_wanted(rate, highest) && rate <= highest + 1) {
                        rates.push_back(std::to_string(rate));
                    }
                }
            }
            return rates;
        }
        if (!between_images()) {
            return {"30", "45", "60"};
        }
        return {"30", "45", "60", "90", "120", "144", "165", "240"};
    }
    if (key == "video.frame_gen") {
        return {"0", "1", "120", "144", "165", "240"};
    }
    if (key == "video.effects") {
        return {"0", "1", "2"};
    }
    if (key == "video.hour") {
        return {"game", "morning", "day", "evening", "night", "cycle", "clock"};
    }
    if (key == "video.weather") {
        return {"game", "rain", "snow", "fog", "changing"};
    }
    if (key == "video.anisotropy") {
        if (kPhone) {
            return {"1", "2", "4"};
        }
        return {"1", "2", "4", "8", "16"};
    }
    if (key == "video.aspect") {
        if (kPhone) {
            return {"16:9", "21:9", "auto"};
        }
        return {"16:9", "16:10", "21:9", "32:9", "auto"};
    }
    if (key == "game.text_speed") {
        return {"1", "2", "3", "0"};
    }
    if (key == "cheats.berries") {
        return {"100", "200", "300", "500", "1000"};
    }
    if (key == "cheats.prices") {
        return {"100", "75", "50", "25", "0"};
    }
    if (key == "cheats.chase_speed") {
        return {"50", "75", "100", "125", "150"};
    }
    if (key == "cheats.damage_dealt") {
        return {"100", "150", "200", "300", "1000"};
    }
    if (key == "cheats.damage_taken") {
        return {"100", "150", "200", "300", "500", "1000", "0", "25", "50", "75"};
    }
    if (key == "cheats.run_speed") {
        return {"100", "125", "150", "200"};
    }
    if (key == "cheats.jump") {
        return {"100", "150", "200", "300"};
    }
    if (key == "overlay.level") {
        return {"minimal", "standard", "full"};
    }
    if (key == "overlay.corner") {
        return {"top_left", "top_right", "bottom_left", "bottom_right"};
    }
    if (key == "online.color") {
        return std::vector<std::string>(std::begin(online::kColorNames), std::end(online::kColorNames));
    }
    if (key == kOnlineHero) {
        return {"save", "pikachu", "oshawott", "snivy", "tepig"};
    }
    if (key == kDevice) {
        return std::vector<std::string>(std::begin(kDeviceNames), std::end(kDeviceNames));
    }
    if (key == kPlayTime) {
        return {};
    }
    if (const Slider* slider = slider_of(key)) {
        std::vector<std::string> values;
        for (int value = slider->low; value <= slider->high; value += slider->step) {
            values.push_back(std::to_string(value));
        }
        return values;
    }
    if (key == "system.interface_language") {
        std::vector<std::string> codes;
        for (const Language& language : kInterfaceLanguages) {
            codes.push_back(language.code);
        }
        return codes;
    }
    if (key == "system.language") {
        std::vector<std::string> codes;
        for (const Language& language : kLanguages) {
            codes.push_back(language.code);
        }
        return codes;
    }
    if (key == "saves.backups") {
        return std::vector<std::string>(std::begin(kBackupCounts), std::end(kBackupCounts));
    }
    if (starts_with(key, "keys.") || starts_with(key, "pad.")) {
        return {};
    }
    if (known(key)) {
        return {"0", "1"};
    }
    return {};
}

std::string shown_value(const std::string& key, const std::string& value) {
    const ui::Text& text = ui::text();
    if (key == "video.scale") {
        if (value == "0") {
            return std::string(ui::label("menu.scale.auto")) + " (" + std::to_string(gx::render::auto_scale()) + "x)";
        }
        return value == "1" ? text.menu_native : value + "x";
    }
    if (key == "video.frame_gen") {
        int hz = pacing::highest_hz();
        if (value == "0" || value.empty()) {
            return text.menu_off;
        }
        if (value == "1") {
            return std::string(ui::label("menu.scale.auto")) + (hz > 0 ? " (" + std::to_string(hz) + ")" : "");
        }
        int wanted = std::atoi(value.c_str());
        return hz > 0 && hz < wanted ? value + " > " + std::to_string(hz) + " (" + std::to_string(hz) + " Hz)" : value;
    }
    if (key == "video.fps" && settings::generated_rate() > 0) {
        return "60";
    }
    if (key == "video.fps") {
        int fps = std::atoi(value.c_str());
        int hz = pacing::highest_hz();
        if (fps > 60 && !pacing::interpolation_wanted(fps, hz)) {
            return value + " > 60 (" + std::to_string(hz) + " Hz)";
        }
        int shown = pacing::capped_rate(fps, hz);
        return shown < fps ? value + " > " + std::to_string(shown) + " (" + std::to_string(hz) + " Hz)" : value;
    }
    if (key == "video.effects") {
        return value == "0" ? text.menu_off : ui::label(value == "1" ? "menu.effects.normal" : "menu.effects.high");
    }
    if (key == "video.hour" || key == "video.weather") {
        return ui::label(((key == "video.hour" ? "menu.hour." : "menu.weather.") + value).c_str());
    }
    if (key == "video.anisotropy") {
        return value == "1" ? text.menu_off : value + "x";
    }
    if (key == "video.aspect") {
        return value == "auto" ? ui::label("menu.aspect.auto") : value == "16:9" ? ui::label("menu.aspect.original") : value;
    }
    if (starts_with(key, "cheats.")) {
        return value + " %";
    }
    if (key == "game.text_speed") {
        return value == "1" ? ui::label("menu.text_speed.original") : value == "0" ? ui::label("menu.text_speed.instant") : value + "x";
    }
    if (key == "overlay.level" || key == "overlay.corner" || key == kDevice || key == "online.color" || key == kOnlineHero) {
        std::string prefix = key == "overlay.level" ? "menu.level." : key == "overlay.corner" ? "menu.corner." : key == "online.color" ? "menu.color." : key == kOnlineHero ? "menu.hero." : "menu.device.";
        return ui::label((prefix + value).c_str());
    }
    if (key == kPlayTime) {
        return value;
    }
    if (slider_of(key)) {
        return value + "%";
    }
    if (key == "system.interface_language") {
        for (const Language& language : kInterfaceLanguages) {
            if (value == language.code) {
                return language.name;
            }
        }
        return "English";
    }
    if (key == "system.language") {
        for (const Language& language : kLanguages) {
            if (value == language.code) {
                return language.name ? language.name : text.menu_system;
            }
        }
        return value;
    }
    if (key == "saves.backups") {
        return value == "0" ? text.menu_off : value;
    }
    if (starts_with(key, "keys.")) {
        return control_names::keys(keymap::parse(value).codes);
    }
    if (starts_with(key, "pad.")) {
        padmap::Binding binding = padmap::parse_binding(value, pad_action(key), game::description().sideways_grip);
        return control_names::pad_binding(binding, gamepad::shown_family());
    }
    return enabled_text(value) ? text.menu_on : text.menu_off;
}

std::string step_value(const std::string& key, const std::string& value, int step) {
    std::vector<std::string> list = choices(key);
    if (list.empty()) {
        return value;
    }
    auto found = std::find(list.begin(), list.end(), value);
    int count = static_cast<int>(list.size());
    int index = 0;
    if (found != list.end()) {
        index = static_cast<int>(found - list.begin());
    } else if (list.size() == 2 && list[0] == "0" && list[1] == "1") {
        index = enabled_text(value) ? 1 : 0;
    } else if (key == "saves.backups" || slider_of(key)) {
        int current = std::atoi(value.c_str());
        while (index + 1 < count && std::atoi(list[static_cast<size_t>(index) + 1].c_str()) <= current) {
            index++;
        }
    } else {
        return list.front();
    }
    if (slider_of(key)) {
        return list[static_cast<size_t>(std::clamp(index + step, 0, count - 1))];
    }
    if (key == kOnlineColor) {
        uint32_t taken = online::colors_taken();
        for (int tries = 0; tries < count; tries++) {
            index = ((index + step) % count + count) % count;
            if (!((taken >> index) & 1u)) {
                return list[static_cast<size_t>(index)];
            }
        }
        return value;
    }
    index = ((index + step) % count + count) % count;
    return list[static_cast<size_t>(index)];
}

void Menu::set_open(bool open) {
    open_ = open;
    g_cheat_step = CheatStep::Closed;
    clear_search();
    capturing_ = false;
    hover_ = Hover{};
    if (open && device_ != Device::Keyboard) {
        device_ = Device::Keyboard;
        selection_ = 0;
        scroll_ = 0;
    }
}

std::vector<std::string> Menu::keys() const {
    if (g_search.empty()) {
        return tab_keys(tab_, device_);
    }
    std::vector<std::string> keys;
    for (const Found& found : search_results(device_)) {
        keys.push_back(found.key);
    }
    return keys;
}

bool Menu::set_hover(const Hover& hover) {
    if (hover_ == hover) {
        return false;
    }
    hover_ = hover;
    return true;
}

void Menu::select_tab(size_t tab) {
    if (tab < kTabCount && (tab != tab_ || !g_search.empty())) {
        clear_search();
        tab_ = tab;
        selection_ = 0;
        scroll_ = 0;
        capturing_ = false;
    }
}

void Menu::select(size_t index) {
    if (index < keys().size()) {
        selection_ = index;
        capturing_ = false;
        keep_visible();
    }
}

bool Menu::popup() const {
    return tab_ == 6 && g_search.empty() && g_cheat_step == CheatStep::Asking && !cheats_open() && achievements::playing();
}

void Menu::scroll_by(int rows) {
    std::vector<int> sizes = heights(tab_, device_, keys());
    size_t last = sizes.size();
    float left = g_list_height;
    while (last > 0 && left >= static_cast<float>(sizes[last - 1])) {
        left -= static_cast<float>(sizes[--last]);
    }
    scroll_ = static_cast<size_t>(std::clamp(static_cast<int>(scroll_) + rows, 0, static_cast<int>(last)));
}

void Menu::keep_visible() {
    std::vector<int> sizes = heights(tab_, device_, keys());
    scroll_ = std::min(scroll_, selection_);
    float used = 0.0f;
    for (size_t i = selection_ + 1; i-- > scroll_;) {
        used += i < sizes.size() ? static_cast<float>(sizes[i]) : 0.0f;
        if (used > g_list_height) {
            scroll_ = i + 1;
            break;
        }
    }
    scroll_by(0);
}

Kind Menu::capture_kind() const {
    std::vector<std::string> keys = this->keys();
    return selection_ < keys.size() ? kind(keys[selection_]) : Kind::Choice;
}

std::vector<Row> Menu::rows() const {
    std::vector<Row> result;
    std::vector<std::string> keys = this->keys();
    std::vector<std::string> titles = sections(tab_, device_, keys);
    for (const std::string& key : keys) {
        Row row;
        row.key = key;
        row.kind = kind(key);
        row.live = live(key);
        row.section = titles[result.size()];
        row.height = height_of(key);
        std::string help_key = key == "video.fps" && !between_images() ? "help.video.fps_without_between" : "help." + key;
        if (key == "video.fps" && row.kind == Kind::Info) {
            help_key = "help.video.fps_locked";
        }
        if (capturing_ && result.size() == selection_ && (row.kind == Kind::Key || row.kind == Kind::Pad)) {
            help_key = row.kind == Kind::Key ? "help.keys" : "help.pad.capture";
        } else if (row.kind == Kind::Pad) {
            std::string name = key.substr(4);
            bool motion = name == "shake" || starts_with(name, "swing_") || starts_with(name, "tilt_");
            help_key = motion ? "pad.motion_help" : name == "pointer" ? "help.pad.pointer" : "help.keys." + name;
        }
        row.help = kConsole && help_about_computer(key) ? "" : ui::label(help_key.c_str());
        if (key == kHdTextures) {
            std::string job = hd_help();
            if (!job.empty()) {
                row.help = job;
            }
        }
        row.label = label_of(key);
        if (key == kDevice) {
            row.value = shown_value(key, kDeviceNames[device_ == Device::Gamepad ? 1 : 0]);
        } else if (key == kPlayTime) {
            row.value = play_time::format(play_time::seconds(), ui::language());
        } else if (key == kUpdate) {
            row.value = update_text();
        } else if (key == kAchievementCount) {
            std::vector<achievements::State> states = achievements::states();
            size_t earned = std::count_if(states.begin(), states.end(), [](const achievements::State& state) { return state.earned; });
            row.value = std::to_string(earned) + " / " + std::to_string(states.size());
        } else if (starts_with(key, kAchievementPrefix)) {
            bool earned = false;
            for (const achievements::State& state : achievements::states()) {
                earned = earned || (kAchievementPrefix + state.name == key && state.earned);
            }
            row.value = ui::label(earned ? "menu.achievement.unlocked" : "menu.achievement.locked");
        } else if (key == kOnlineStatus) {
            row.value = online_status_text();
        } else if (key == kOnlineCode) {
            row.value = online::room_code();
        } else if (key == kOnlineLocal) {
            row.value = online::local_address();
        } else if (g_field && key == g_field) {
            row.value = field_text();
        } else if (key == kOnlineName || key == kOnlineAddress) {
            row.value = settings::text(key.c_str(), nullptr);
            if (row.value.empty()) {
                row.value = ui::label("saves.cloud.do_enter");
            }
        } else if (key == kOnlineHost) {
            row.value = ui::label("online.do_host");
        } else if (key == kOnlineJoin) {
            row.value = ui::label("online.do_join");
        } else if (key == kOnlineLeave) {
            row.value = ui::label("online.do_leave");
        } else if (key == kOnlineCopy) {
            row.value = ui::label(!g_copied_code.empty() && g_copied_code == online::room_code() ? "online.do_copied" : "online.do_copy");
        } else if (key == kOnlinePlayers) {
            row.value = ui::label(ghosts::list_open() ? "online.do_hide" : "online.do_show");
        } else if (key == kCloudStatus) {
            row.value = cloud_status_text();
        } else if (key == kCloudCode) {
            row.value = code_entry_text();
        } else if (key == kCloudAdd) {
            row.value = ui::label("saves.cloud.do_add");
        } else if (key == kCloudCreate) {
            row.value = ui::label("saves.cloud.do_create");
        } else if (key == kCloudEnter) {
            row.value = ui::label("saves.cloud.do_enter");
        } else if (key == kCloudErase) {
            row.value = ui::label("saves.cloud.do_erase");
        } else if (key == kCloudCancel) {
            row.value = ui::label("saves.cloud_cancel");
        } else if (key == kCheatsUnlock || key == kCheatsConfirm || key == kCheatsCancel) {
            row.value = ui::label(("cheats.do." + key.substr(7)).c_str());
        } else if (key == kCheatsWarning || key == kCheatsNeedSave) {
            row.value = "";
        } else if (key == kCloudOff) {
            row.value = ui::label("saves.cloud.do_off");
        } else if (key == kCloudKeepHere) {
            row.value = play_time::format(play_time::seconds(), ui::language());
        } else if (key == kCloudKeepOther) {
            row.value = cloud::other_device() + " - " + play_time::format(cloud::other_seconds(), ui::language());
        } else if (key == kHdTextures) {
            row.value = hd_text();
        } else if (key == kAutoSetup) {
            row.value = ui::label("video.auto.start");
        } else if (key == kPickEffects) {
            row.value = ui::label(g_picking_effects ? "menu.pick.close" : "menu.pick");
        } else if (key == kPhotoMode) {
            row.value = kPhone ? ui::label("video.auto.start") : shown_value("keys.photo", settings::text("keys.photo", nullptr));
        } else if (key == kFlyCamera) {
            row.value = shown_value("keys.fly_camera", settings::text("keys.fly_camera", nullptr));
        } else if (row.kind != Kind::Button) {
            std::string value = settings::text(key.c_str(), nullptr);
            row.value = shown_value(key, value);
            row.on = row.kind == Kind::Toggle && enabled_text(value);
            row.standard = value == settings::default_of(key.c_str());
            if (row.kind == Kind::Swatches) {
                row.swatches_taken = online::colors_taken();
                for (uint32_t i = 0; i < std::size(online::kColorNames); i++) {
                    row.swatches.push_back(online::color_value(i));
                    if (value == online::kColorNames[i]) {
                        row.swatch = static_cast<int>(i);
                    }
                }
            }
            if (const Slider* slider = slider_of(key)) {
                row.fraction = std::clamp((std::atoi(value.c_str()) - slider->low) / static_cast<double>(slider->high - slider->low), 0.0, 1.0);
            }
        }
        result.push_back(row);
    }
    return result;
}

std::string Menu::capture(const std::string& name) {
    std::vector<std::string> keys = this->keys();
    if (!capturing_ || selection_ >= keys.size() || name.empty()) {
        return "";
    }
    capturing_ = false;
    const std::string& key = keys[selection_];
    settings::store(key.c_str(), name);
    int physical = padmap::physical_from_name(name);
    if (starts_with(key, "pad.") && physical >= 0) {
        bool sideways = game::description().sideways_grip;
        for (size_t i = 0; i < padmap::kActionCount; i++) {
            std::string other = padmap::setting_key(i);
            if (other == key) {
                continue;
            }
            std::string value = settings::text(other.c_str(), nullptr);
            std::string kept = padmap::without(value, physical, i, sideways);
            if (kept != padmap::format_binding(padmap::parse_binding(value, i, sideways))) {
                settings::store(other.c_str(), kept);
            }
        }
    }
    return key;
}

std::string Menu::set_toggle(size_t row, bool on) {
    std::vector<std::string> list = keys();
    if (row >= list.size() || kind(list[row]) != Kind::Toggle) {
        return "";
    }
    const std::string& key = list[row];
    if (enabled_text(settings::text(key.c_str(), nullptr)) == on) {
        return "";
    }
    settings::store(key.c_str(), on ? "1" : "0");
    return key;
}

std::string Menu::set_swatch(size_t row, double fraction) {
    std::vector<std::string> list = keys();
    if (row >= list.size() || kind(list[row]) != Kind::Swatches) {
        return "";
    }
    size_t count = std::size(online::kColorNames);
    size_t index = std::min(count - 1, static_cast<size_t>(std::clamp(fraction, 0.0, 1.0) * static_cast<double>(count)));
    if ((online::colors_taken() >> index) & 1u) {
        return "";
    }
    if (settings::text(list[row].c_str(), nullptr) == online::kColorNames[index]) {
        return "";
    }
    settings::store(list[row].c_str(), online::kColorNames[index]);
    return list[row];
}

std::string Menu::set_fraction(size_t row, double fraction) {
    std::vector<std::string> keys = this->keys();
    const Slider* slider = row < keys.size() ? slider_of(keys[row]) : nullptr;
    if (!slider) {
        return "";
    }
    int steps = (slider->high - slider->low) / slider->step;
    int value = slider->low + static_cast<int>(std::clamp(fraction, 0.0, 1.0) * steps + 0.5) * slider->step;
    settings::store(slider->key, std::to_string(value));
    return slider->key;
}

std::string Menu::handle(Action action) {
    std::vector<std::string> keys = this->keys();
    size_t count = keys.size();
    if (g_searching) {
        g_searching = false;
        if (action == Action::Close) {
            clear_search();
            selection_ = 0;
            scroll_ = 0;
            return "";
        }
    } else if (action == Action::Close && !g_search.empty() && !capturing_ && !g_field) {
        clear_search();
        selection_ = 0;
        scroll_ = 0;
        return "";
    }
    if (count == 0) {
        if (action == Action::TabPrevious || action == Action::TabNext) {
            select_tab(tab_);
        }
        return "";
    }
    selection_ = std::min(selection_, count - 1);
    if (capturing_) {
        capturing_ = false;
        return "";
    }
    if (popup() && (action == Action::Previous || action == Action::Next)) {
        selection_ = selection_ == 0 ? 1 : 0;
        return "";
    }
    if (popup() && (action == Action::Close || action == Action::TabPrevious || action == Action::TabNext)) {
        g_cheat_step = CheatStep::Closed;
        selection_ = 0;
        return "";
    }
    const std::string key = keys[selection_];
    Kind type = kind(key);
    bool changes_value = action == Action::Previous || action == Action::Next || action == Action::Accept;
    if (changes_value && key == kDevice) {
        device_ = device_ == Device::Keyboard ? Device::Gamepad : Device::Keyboard;
        scroll_ = 0;
        return "";
    }
    if (action == Action::Accept && key == kUpdate && update::state() == update::State::Newer) {
        update::open_page();
        return "";
    }
    if (g_field && action == Action::Close) {
        if (g_field_text.empty()) {
            close_field();
        } else {
            g_field_text.pop_back();
        }
        return "";
    }
    if (g_field && key != g_field) {
        leave_field();
    } else if (g_field && (action == Action::Up || action == Action::Down || action == Action::TabPrevious || action == Action::TabNext)) {
        leave_field();
    }
    bool field_was_open = g_field != nullptr;
    if (changes_value && ((starts_with(key, "saves.cloud_") && cloud_action(key, action)) || (starts_with(key, "online.") && online_action(key, action)) || (starts_with(key, "cheats.") && cheats_action(key, action)))) {
        std::vector<std::string> updated = this->keys();
        auto opened = g_field ? std::find(updated.begin(), updated.end(), g_field) : updated.end();
        selection_ = !field_was_open && opened != updated.end() ? static_cast<size_t>(opened - updated.begin()) : popup() ? 1 : std::min(selection_, updated.size() - 1);
        keep_visible();
        return "";
    }
    if (changes_value && type == Kind::Info) {
        return "";
    }
    if (changes_value && key == kPickEffects) {
        g_picking_effects = !g_picking_effects;
        return "";
    }
    switch (action) {
    case Action::Up:
        selection_ = (selection_ + count - 1) % count;
        keep_visible();
        return "";
    case Action::Down:
        selection_ = (selection_ + 1) % count;
        keep_visible();
        return "";
    case Action::Close:
        open_ = false;
        return "";
    case Action::TabPrevious:
    case Action::TabNext: {
        size_t tab = tab_;
        do {
            tab = (tab + (action == Action::TabNext ? 1 : kTabCount - 1)) % kTabCount;
        } while (!tab_shown(tab));
        select_tab(tab);
        return "";
    }
    case Action::Accept:
        if (type == Kind::Key || type == Kind::Pad) {
            capturing_ = true;
            return "";
        }
        if (type == Kind::Button) {
            if (key == kAutoSetup) {
                if (auto_setup::available()) {
                    auto_setup::start();
                    open_ = false;
                }
                return "";
            }
            if (key == kPhotoMode) {
                photo_mode::toggle();
                open_ = false;
                return "";
            }
            if (key == kFlyCamera) {
                free_camera::toggle_fly();
                open_ = false;
                return "";
            }
            if (key == kHdTextures) {
                hd_textures::start();
                settings::store("video.custom_textures", "1");
                return "video.custom_textures";
            }
            if (key == kResetColors) {
                for (const color::Range& range : color::kRanges) {
                    settings::store(range.key, "100");
                }
            } else if (key == kResetKeys) {
                for (size_t i = 0; i < keymap::kActionCount; i++) {
                    settings::store(keymap::setting_key(i).c_str(), keymap::local_defaults(i));
                }
            } else {
                for (size_t i = 0; i < padmap::kActionCount; i++) {
                    settings::store(padmap::setting_key(i).c_str(), padmap::format_binding(padmap::default_binding(i, game::description().sideways_grip)));
                }
            }
            return key;
        }
        if (type == Kind::Slider) {
            return "";
        }
        [[fallthrough]];
    case Action::Previous:
    case Action::Next: {
        if (type != Kind::Choice && type != Kind::Slider && type != Kind::Swatches && !(type == Kind::Toggle && action == Action::Accept)) {
            return "";
        }
        std::string current = settings::text(key.c_str(), nullptr);
        std::string next = step_value(key, current, action == Action::Previous ? -1 : 1);
        if (next == current) {
            return "";
        }
        // Every image above 60 would be drawn whole with these effects, which slows the game down: they are generated instead.
        int limit = kDirect3d && key == "video.effects" && settings::text("video.effects", nullptr) == "0" && settings::generated_rate() == 0 ? settings::game_rate() : 0;
        settings::store(key.c_str(), next);
        if (limit > 60) {
            settings::store("video.frame_gen", limit >= pacing::highest_hz() ? "1" : std::to_string(limit));
            settings::store("video.fps", "60");
        }
        return key;
    }
    }
    return "";
}

void open_search(bool by_key) {
    close_field();
    close_code_entry();
    g_search_letter = by_key;
    g_searching = true;
    g_keyboard_wanted = true;
}

bool searching() {
    return g_searching;
}

const std::string& search_text() {
    return g_search;
}

bool type_code(const char* text) {
    if (g_searching && text) {
        if (std::exchange(g_search_letter, false) && (*text == 'f' || *text == 'F')) {
            return true;
        }
        if (g_search.size() + std::strlen(text) <= kLongestSearch && !(g_search.empty() && *text == ' ')) {
            g_search += text;
        }
        return true;
    }
    if (g_field && text) {
        for (; *text; text++) {
            char character = *text;
            if (g_field == kOnlineAddress) {
                character = static_cast<char>(std::toupper(static_cast<unsigned char>(character)));
                character = character == 'O' ? '0' : (character == 'I' || character == 'L') ? '1' : character;
            }
            if (character != 0 && std::strchr(field_letters(), character)) {
                g_field_picking = false;
                add_field_character(character);
            }
        }
        return true;
    }
    if (!g_code_entry || !text) {
        return false;
    }
    for (; *text && g_code_entry; text++) {
        char character = static_cast<char>(std::toupper(static_cast<unsigned char>(*text)));
        character = character == 'O' ? '0' : (character == 'I' || character == 'L') ? '1' : character;
        if (character != 0 && std::strchr(cloud::code_letters(), character)) {
            add_code_character(character);
        }
    }
    return true;
}

bool name_field_open() {
    return g_field == kOnlineName || g_searching;
}

bool text_field_open() {
    return g_field != nullptr || g_code_entry || g_searching;
}

bool code_entry_open() {
    return g_code_entry || g_field || g_searching;
}

void paste_text(const std::string& text) {
    if (g_field) {
        g_field_text.clear();
        g_field_picking = false;
    }
    type_code(text.c_str());
}

void cancel_text_field() {
    if (g_field) {
        close_field();
    }
}

bool take_keyboard_request() {
    bool wanted = g_keyboard_wanted;
    g_keyboard_wanted = false;
    return wanted;
}

bool code_entry_key(unsigned key) {
    if (g_searching) {
        if (key == 0x08) {
            erase_last(g_search);
        } else if (key == 0x1B) {
            clear_search();
        } else if (key == 0x0D) {
            g_searching = false;
        } else if (key == 0x09 || key == 0x21 || key == 0x22) {
            return false;
        }
        return true;
    }
    if (g_field) {
        if (key == 0x08) {
            if (!g_field_text.empty()) {
                g_field_text.pop_back();
            }
        } else if (key == 0x1B) {
            close_field();
        } else if (key == 0x0D) {
            commit_field();
        } else if (key == 0x6E || key == 0xBC || key == 0xBE) {
            type_code(".");
        } else if (key >= 0x60 && key <= 0x69) {
            const char digit[2] = {static_cast<char>('0' + (key - 0x60)), 0};
            type_code(digit);
        } else if ((key >= '0' && key <= '9') || (key >= 'A' && key <= 'Z')) {
            if (g_field != kOnlineName) {
                const char letter[2] = {static_cast<char>(key), 0};
                type_code(letter);
            }
        } else if (key != 0x20 && key != 0x25 && key != 0x27) {
            return false;
        }
        return true;
    }
    if (!g_code_entry) {
        return false;
    }
    if (key == 0x08) {
        if (!g_code_typed.empty()) {
            g_code_typed.pop_back();
        }
        return true;
    }
    if (key == 0x1B) {
        close_code_entry();
        return true;
    }
    if (key == 0x20 || key == 0x25 || key == 0x27) {
        return true;
    }
    if (key >= 0x60 && key <= 0x69) {
        key = '0' + (key - 0x60);
    }
    if (!((key >= '0' && key <= '9') || (key >= 'A' && key <= 'Z'))) {
        return false;
    }
    const char text[2] = {static_cast<char>(key), 0};
    type_code(text);
    return true;
}

uint32_t Repeat::update(uint32_t held, int64_t now) {
    uint32_t pressed = held & ~previous_;
    uint32_t fired = pressed;
    uint32_t repeating = held & previous_ & repeating_;
    if (pressed & repeating_) {
        next_ = now + delay_;
    } else if (repeating && now >= next_) {
        fired |= repeating;
        next_ = now + interval_;
    }
    previous_ = held;
    return fired;
}

int Layout::px(double size) const {
    return static_cast<int>(std::lround(size * scale));
}

Layout layout(const Client& client, const Menu& menu, const std::vector<Row>& rows) {
    constexpr int kLargest = 2160;
    Layout result;
    if (client.width <= 0 || client.height <= 0) {
        return result;
    }
    double shrink = std::min(1.0, static_cast<double>(kLargest) / client.height);
    auto reduced = [&](int size) { return static_cast<int>(std::lround(size * shrink)); };
    result.width = std::max(1, reduced(client.width));
    result.height = std::max(1, reduced(client.height));
    result.popup = menu.popup();
    int left = reduced(client.left);
    int top = reduced(client.top);
    int right = result.width - reduced(client.right);
    result.scale = std::max(0.2f, std::min(static_cast<float>(right - left) / 1920.0f, static_cast<float>(result.height - top) / 1080.0f));
    auto px = [&](double size) { return result.px(size); };

    result.bar = {0, top, result.width, px(82)};
    result.sign = {left + px(24), top + px(-65), px(350), px(135)};
    result.close = {right - px(24 + 46), top + px(16), px(46), px(46)};
    result.foot = {0, result.height - px(58), result.width, px(58)};
    result.card = {left + px(27), top + px(112), px(790), result.foot.y - px(20) - top - px(112)};
    result.search = {result.card.x + px(22), result.card.y + px(20), result.card.width - px(44), px(46)};
    int list_top = result.search.y + result.search.height + px(8);
    result.list = {result.search.x, list_top, result.search.width, result.card.y + result.card.height - px(18) - list_top};
    result.help = {left + px(837), result.foot.y - px(20 + 200), px(720), px(200)};
    g_list_height = std::max(static_cast<float>(kRowHeight), static_cast<float>(result.list.height) / result.scale);

    int tabs_left = left + px(390);
    int room = result.close.x - px(20) - tabs_left;
    std::vector<size_t> shown;
    for (size_t tab = 0; tab < kTabCount; tab++) {
        if (tab_shown(tab)) {
            shown.push_back(tab);
        }
    }
    int padding = px(20);
    std::vector<int> widths;
    int total = 0;
    for (result.tab_text = std::max(8, px(21)); result.tab_text >= 7; result.tab_text--) {
        canvas::Face face = canvas::make_face(canvas::FontId::Heavy, result.tab_text);
        widths.clear();
        total = 0;
        for (size_t tab : shown) {
            widths.push_back(static_cast<int>(std::ceil(canvas::text_width(face, tab_label(tab)))) + padding * 2);
            total += widths.back();
        }
        if (total <= room) {
            break;
        }
        padding = std::max(px(12), padding - 1);
    }
    double gap = std::clamp(static_cast<double>(room - total) / std::max<size_t>(1, shown.size() - 1), 0.0, static_cast<double>(px(40)));
    double x = tabs_left;
    for (size_t i = 0; i < shown.size(); i++) {
        result.tabs[shown[i]] = {static_cast<int>(x), top + px(11), widths[i], px(55)};
        x += widths[i] + gap;
    }

    result.rows.resize(rows.size());
    result.sections.resize(rows.size());
    int y = result.list.y;
    int end = result.list.y + result.list.height;
    size_t index = std::min(menu.scroll(), rows.size());
    for (; index < rows.size(); index++) {
        int title = rows[index].section.empty() ? 0 : px(kSectionHeight);
        int height = px(rows[index].height);
        if (y + title + height > end + px(2)) {
            break;
        }
        result.sections[index] = {result.list.x, y, title ? result.list.width : 0, title};
        result.rows[index] = {result.list.x, y + title, result.list.width, height};
        y += title + height;
    }
    result.scrolls = menu.scroll() > 0 || index < rows.size();
    return result;
}

Rect place(int client_width, int client_height, int width, int height) {
    Rect result;
    if (client_width <= 0 || client_height <= 0 || width <= 0 || height <= 0) {
        return result;
    }
    double scale = std::min(static_cast<double>(client_width) / width, static_cast<double>(client_height) / height);
    result.width = std::max(1, static_cast<int>(std::lround(width * scale)));
    result.height = std::max(1, static_cast<int>(std::lround(height * scale)));
    result.x = (client_width - result.width) / 2;
    result.y = (client_height - result.height) / 2;
    return result;
}

Rect control_rect(const Layout& layout, size_t row) {
    Rect r = row < layout.rows.size() ? layout.rows[row] : Rect{};
    Rect result;
    if (r.width <= 0) {
        return result;
    }
    result.width = layout.px(272);
    result.height = layout.px(38);
    result.x = r.x + r.width - layout.px(16) - result.width;
    result.y = r.y + (r.height - result.height) / 2;
    return result;
}

Rect popup_rect(const Layout& layout) {
    Rect result;
    result.width = layout.px(880);
    result.height = layout.px(430);
    result.x = (layout.width - result.width) / 2;
    result.y = (layout.height - result.height) / 2;
    return result;
}

Rect popup_button_rect(const Layout& layout, int button) {
    Rect popup = popup_rect(layout);
    Rect result;
    result.width = layout.px(340);
    result.height = layout.px(64);
    int gap = layout.px(50);
    result.x = popup.x + (popup.width - result.width * 2 - gap) / 2 + button * (result.width + gap);
    result.y = popup.y + popup.height - layout.px(46) - result.height;
    return result;
}

Hover hit_test(const Layout& layout, const Rect& placed, int x, int y) {
    Hover result;
    if (placed.width <= 0 || placed.height <= 0 || x < placed.x || y < placed.y || x >= placed.x + placed.width || y >= placed.y + placed.height) {
        return result;
    }
    int bx = static_cast<int>(static_cast<int64_t>(x - placed.x) * layout.width / placed.width);
    int by = static_cast<int>(static_cast<int64_t>(y - placed.y) * layout.height / placed.height);
    auto inside = [&](const Rect& rect, int margin) {
        return rect.width > 0 && bx >= rect.x - margin && bx < rect.x + rect.width + margin && by >= rect.y - margin && by < rect.y + rect.height + margin;
    };
    int margin = layout.px(12);
    if (layout.popup) {
        for (int button = 0; button < 2; button++) {
            if (inside(popup_button_rect(layout, button), 0)) {
                result.row = button;
                result.part = Part::Value;
            }
        }
        return result;
    }
    if (inside(layout.close, margin)) {
        result.part = Part::Close;
        return result;
    }
    if (inside(layout.search, 0)) {
        result.part = Part::Search;
        return result;
    }
    for (size_t tab = 0; tab < kTabCount; tab++) {
        if (inside(layout.tabs[tab], 0)) {
            result.part = Part::Tab;
            result.tab = static_cast<int>(tab);
            return result;
        }
    }
    for (size_t row = 0; row < layout.rows.size(); row++) {
        if (!inside(layout.rows[row], 0)) {
            continue;
        }
        result.row = static_cast<int>(row);
        result.part = Part::Label;
        Rect control = control_rect(layout, row);
        if (bx >= control.x - margin && bx < control.x + control.width + margin) {
            int arrow = layout.px(48);
            result.part = bx < control.x + arrow ? Part::Previous : bx >= control.x + control.width - arrow ? Part::Next : Part::Value;
        }
        return result;
    }
    return result;
}

double slider_fraction(const Layout& layout, const Rect& placed, size_t row, int x) {
    Rect control = control_rect(layout, row);
    if (placed.width <= 0 || control.width <= 0) {
        return 0.0;
    }
    int bx = static_cast<int>(static_cast<int64_t>(x - placed.x) * layout.width / placed.width);
    int left = control.x + layout.px(11);
    int right = control.x + control.width - layout.px(90);
    return std::clamp((bx - left) / static_cast<double>(right - left), 0.0, 1.0);
}

double control_fraction(const Layout& layout, const Rect& placed, size_t row, int x) {
    Rect control = control_rect(layout, row);
    if (placed.width <= 0 || control.width <= 0) {
        return 0.0;
    }
    double bx = static_cast<double>(x - placed.x) * layout.width / placed.width;
    return std::clamp((bx - control.x) / std::max(1, control.width), 0.0, 1.0);
}

void show_overlay(Image image) {
    std::lock_guard<std::mutex> lock(g_overlay_mutex);
    g_overlay = std::move(image);
    g_overlay_visible = true;
    g_overlay_version++;
}

void hide_overlay() {
    std::lock_guard<std::mutex> lock(g_overlay_mutex);
    if (!g_overlay_visible) {
        return;
    }
    g_overlay_visible = false;
    g_overlay_version++;
}

bool take_overlay(uint64_t& version, Image& image, bool& visible) {
    std::lock_guard<std::mutex> lock(g_overlay_mutex);
    if (version == g_overlay_version) {
        return false;
    }
    version = g_overlay_version;
    visible = g_overlay_visible;
    image = std::move(g_overlay);
    g_overlay = Image{};
    return true;
}

std::string online_status_line() {
    return online_status_text();
}

}
