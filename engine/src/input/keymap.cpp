#include "wp/keymap.h"

#include <algorithm>
#include <cctype>

#ifdef _WIN32
#include <windows.h>
#endif

#include "wp/input.h"

namespace wp::keymap {

namespace {

constexpr ActionInfo kActions[kActionCount] = {
    {"a", input::kButtonA, "E"},
    {"b", input::kButtonB, "C"},
    {"one", input::kButtonOne, "MouseLeft,Backspace"},
    {"two", input::kButtonTwo, "Space,Enter"},
    {"plus", input::kButtonPlus, "Tab"},
    {"minus", input::kButtonMinus, "P"},
    {"home", input::kButtonHome, "H"},
    {"up", input::kButtonUp, "Up,W"},
    {"down", input::kButtonDown, "Down,S"},
    {"left", input::kButtonLeft, "Left,A"},
    {"right", input::kButtonRight, "Right,D"},
    {"shake", input::kMotionShake, "MouseRight"},
    {"swing_up", input::kMotionSwingUp, "WheelUp,T"},
    {"swing_down", input::kMotionSwingDown, "WheelDown,G"},
    {"tilt_left", input::kMotionTiltLeft, "J"},
    {"tilt_right", input::kMotionTiltRight, "L"},
    {"tilt_up", input::kMotionTiltUp, "I"},
    {"tilt_down", input::kMotionTiltDown, "K"},
    {"shake_left", input::kMotionShakeLeft, "Q"},
    {"shake_right", input::kMotionShakeRight, "E"},
    {"screenshot", 0, "F9"},
    {"mouse_motion", 0, "Z"},
    {"pointer", 0, "Ctrl"},
    {"overlay", 0, "F2"},
    {"fly_camera", 0, "F6"},
    {"photo", 0, "F7"},
    {"player_list", 0, "F3"},
    {"chat", 0, "T"},
};

struct Key {
    const char* name;
    int code;
};

struct Legacy {
    Action action;
    const char* keys;
};

constexpr Legacy kLegacyDirections[] = {{Action::Up, "Up,A"}, {Action::Down, "Down,D"}, {Action::Left, "Left,S"}, {Action::Right, "Right,W"}};

constexpr Legacy kPreviousDefaults[] = {
    {Action::A, "Enter,Space,MouseLeft"},  {Action::B, "Backspace,MouseRight"}, {Action::One, "1"},
    {Action::Two, "2"},                    {Action::Plus, "Plus,NumPlus"},       {Action::Minus, "Minus,NumMinus"},
    {Action::Shake, "MouseMiddle,LeftShift"}, {Action::TiltLeft, "Q"},           {Action::TiltRight, "E"},
    {Action::TiltUp, "R"},                 {Action::TiltDown, "F"},
};

constexpr Key kKeys[] = {
    {"MouseLeft", 0x01},  {"MouseRight", 0x02},  {"MouseMiddle", 0x04}, {"MouseX1", 0x05},     {"MouseX2", 0x06},
    {"WheelUp", kWheelUp}, {"WheelDown", kWheelDown},
    {"Backspace", 0x08},  {"Tab", 0x09},         {"Enter", 0x0D},       {"Shift", 0x10},       {"Ctrl", 0x11},
    {"Alt", 0x12},        {"Pause", 0x13},       {"CapsLock", 0x14},    {"Escape", 0x1B},      {"Space", 0x20},
    {"PageUp", 0x21},     {"PageDown", 0x22},    {"End", 0x23},         {"Home", 0x24},        {"Left", 0x25},
    {"Up", 0x26},         {"Right", 0x27},       {"Down", 0x28},        {"Insert", 0x2D},      {"Delete", 0x2E},
    {"Num0", 0x60},       {"Num1", 0x61},        {"Num2", 0x62},        {"Num3", 0x63},        {"Num4", 0x64},
    {"Num5", 0x65},       {"Num6", 0x66},        {"Num7", 0x67},        {"Num8", 0x68},        {"Num9", 0x69},
    {"NumMultiply", 0x6A}, {"NumPlus", 0x6B},    {"NumMinus", 0x6D},    {"NumPeriod", 0x6E},   {"NumDivide", 0x6F},
    {"LeftShift", 0xA0},  {"RightShift", 0xA1},  {"LeftCtrl", 0xA2},    {"RightCtrl", 0xA3},   {"LeftAlt", 0xA4},
    {"RightAlt", 0xA5},   {"Semicolon", 0xBA},   {"Plus", 0xBB},        {"Comma", 0xBC},       {"Minus", 0xBD},
    {"Period", 0xBE},     {"Slash", 0xBF},       {"Backquote", 0xC0},   {"LeftBracket", 0xDB}, {"Backslash", 0xDC},
    {"RightBracket", 0xDD}, {"Quote", 0xDE},
};

constexpr int kF1 = 0x70;
constexpr int kF10 = 0x79;
constexpr int kF11 = 0x7A;
constexpr int kF24 = 0x87;

std::string lower(const std::string& text) {
    std::string result = text;
    std::transform(result.begin(), result.end(), result.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return result;
}

std::string trimmed(const std::string& text) {
    size_t first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return "";
    }
    size_t last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
}

}

const ActionInfo& action(Action which) {
    return kActions[static_cast<size_t>(which)];
}

const ActionInfo& action(size_t index) {
    return kActions[index];
}

std::string setting_key(size_t index) {
    return std::string("keys.") + kActions[index].name;
}

int key_code(const std::string& name) {
    std::string key = lower(trimmed(name));
    if (key.size() == 1 && std::isalnum(static_cast<unsigned char>(key[0]))) {
        return std::toupper(static_cast<unsigned char>(key[0]));
    }
    if (key.size() >= 2 && key.size() <= 3 && key[0] == 'f' && std::all_of(key.begin() + 1, key.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); })) {
        int number = std::stoi(key.substr(1));
        if (number >= 1 && number <= kF24 - kF1 + 1 && key[1] != '0') {
            return kF1 + number - 1;
        }
        return -1;
    }
    for (const Key& entry : kKeys) {
        if (lower(entry.name) == key) {
            return entry.code;
        }
    }
    return -1;
}

std::string key_name(int code) {
    if ((code >= '0' && code <= '9') || (code >= 'A' && code <= 'Z')) {
        return std::string(1, static_cast<char>(code));
    }
    if (code >= kF1 && code <= kF24) {
        return "F" + std::to_string(code - kF1 + 1);
    }
    for (const Key& entry : kKeys) {
        if (entry.code == code) {
            return entry.name;
        }
    }
    return "";
}

bool reserved(int code) {
    return code == kF1 || code == kF10 || code == kF11;
}

Parsed parse(const std::string& list) {
    Parsed result;
    size_t start = 0;
    while (start <= list.size()) {
        size_t comma = list.find(',', start);
        std::string token = trimmed(list.substr(start, comma == std::string::npos ? std::string::npos : comma - start));
        if (!token.empty()) {
            int code = key_code(token);
            if (code < 0 || reserved(code)) {
                result.invalid.push_back(token);
            } else if (std::find(result.codes.begin(), result.codes.end(), code) == result.codes.end()) {
                result.codes.push_back(code);
            }
        }
        if (comma == std::string::npos) {
            break;
        }
        start = comma + 1;
    }
    return result;
}

std::string format(const std::vector<int>& codes, const char* separator) {
    std::string result;
    for (int code : codes) {
        std::string name = key_name(code);
        if (name.empty()) {
            continue;
        }
        if (!result.empty()) {
            result += separator;
        }
        result += name;
    }
    return result;
}

bool Bindings::has(Action which, int code) const {
    const std::vector<int>& list = of(which);
    return std::find(list.begin(), list.end(), code) != list.end();
}

bool Bindings::bound(int code) const {
    for (const std::vector<int>& list : codes) {
        if (std::find(list.begin(), list.end(), code) != list.end()) {
            return true;
        }
    }
    return false;
}

std::string localize(const std::string& list, const std::function<int(int letter)>& letter) {
    std::string result;
    size_t start = 0;
    while (start <= list.size()) {
        size_t comma = list.find(',', start);
        std::string token = list.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
        if (token.size() == 1 && std::isalpha(static_cast<unsigned char>(token[0]))) {
            token = std::string(1, static_cast<char>(letter(std::toupper(static_cast<unsigned char>(token[0])))));
        }
        result += (result.empty() && start == 0 ? "" : ",") + token;
        if (comma == std::string::npos) {
            break;
        }
        start = comma + 1;
    }
    return result;
}

int local_letter(int us) {
#ifdef _WIN32
    static constexpr UINT kScanCodes[26] = {0x1E, 0x30, 0x2E, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32,
                                            0x31, 0x18, 0x19, 0x10, 0x13, 0x1F, 0x14, 0x16, 0x2F, 0x11, 0x2D, 0x15, 0x2C};
    if (us < 'A' || us > 'Z') {
        return us;
    }
    UINT local = MapVirtualKeyExA(kScanCodes[us - 'A'], MAPVK_VSC_TO_VK, GetKeyboardLayout(0));
    return local >= 'A' && local <= 'Z' ? static_cast<int>(local) : us;
#else
    return us;
#endif
}

std::string local_defaults(size_t index) {
    return localize(kActions[index].defaults, local_letter);
}

const char* previous_defaults(size_t index) {
    for (const Legacy& entry : kPreviousDefaults) {
        if (static_cast<size_t>(entry.action) == index) {
            return entry.keys;
        }
    }
    return nullptr;
}

bool attraction_only(size_t index) {
    return index == static_cast<size_t>(Action::ShakeLeft) || index == static_cast<size_t>(Action::ShakeRight);
}

std::vector<size_t> outdated(const std::function<std::string(const std::string& key)>& value, const std::function<int(int letter)>& letter) {
    std::vector<std::vector<int>> stored(kActionCount);
    std::vector<bool> moving(kActionCount, false);
    for (size_t i = 0; i < kActionCount; i++) {
        stored[i] = parse(value(setting_key(i))).codes;
        const char* previous = previous_defaults(i);
        moving[i] = previous && (stored[i] == parse(previous).codes || stored[i] == parse(localize(previous, letter)).codes);
    }
    for (bool changed = true; changed;) {
        changed = false;
        for (size_t i = 0; i < kActionCount; i++) {
            if (!moving[i]) {
                continue;
            }
            for (int code : parse(localize(kActions[i].defaults, letter)).codes) {
                for (size_t other = 0; other < kActionCount; other++) {
                    if (moving[i] && other != i && !moving[other] && !attraction_only(other) && std::find(stored[other].begin(), stored[other].end(), code) != stored[other].end()) {
                        moving[i] = false;
                        changed = true;
                    }
                }
            }
        }
    }
    std::vector<size_t> result;
    for (size_t i = 0; i < kActionCount; i++) {
        if (moving[i]) {
            result.push_back(i);
        }
    }
    return result;
}

bool mouse(int code) {
    return code == 0x01 || code == 0x02 || code == 0x04 || code == 0x05 || code == 0x06 || code == kWheelUp || code == kWheelDown;
}

Bindings defaults() {
    Bindings result;
    for (size_t i = 0; i < kActionCount; i++) {
        result.codes[i] = parse(local_defaults(i)).codes;
    }
    return result;
}

std::vector<size_t> unlocalized(const std::function<std::string(const std::string& key)>& value) {
    std::vector<size_t> result;
    for (size_t i = 0; i < kActionCount; i++) {
        const char* us = action(static_cast<Action>(i)).defaults;
        if (local_defaults(i) == us) {
            continue;
        }
        if (parse(value(setting_key(i))).codes != parse(us).codes) {
            return {};
        }
        result.push_back(i);
    }
    return result;
}

bool legacy_directions(const std::function<std::string(const std::string& key)>& value) {
    for (const Legacy& entry : kLegacyDirections) {
        if (parse(value(setting_key(static_cast<size_t>(entry.action)))).codes != parse(entry.keys).codes) {
            return false;
        }
    }
    return true;
}

bool direction(size_t index) {
    return index >= static_cast<size_t>(Action::Up) && index <= static_cast<size_t>(Action::Right);
}

Bindings load(const std::function<std::string(const std::string& key)>& value, std::vector<std::string>& invalid) {
    Bindings result;
    bool legacy = legacy_directions(value);
    for (size_t i = 0; i < kActionCount; i++) {
        std::string key = setting_key(i);
        Parsed parsed = parse(legacy && direction(i) ? local_defaults(i) : value(key));
        for (const std::string& name : parsed.invalid) {
            invalid.push_back(key + ": " + name);
        }
        result.codes[i] = parsed.codes;
    }
    return result;
}

}
