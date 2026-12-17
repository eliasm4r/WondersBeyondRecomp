#include "wp/text_entry.h"

#include <cctype>
#include <mutex>

#include "wp/chat.h"
#include "wp/online.h"

namespace wp::entry {

namespace {

constexpr int kBackspace = 0x08;
constexpr int kReturn = 0x0D;
constexpr int kEscape = 0x1B;
constexpr const char* kCodeLetters = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
constexpr const char* kNameLetters = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_. ";

std::mutex g_mutex;
Result g_result = Result::Idle;
std::string g_text;
size_t g_limit = 0;
bool g_code = false;
int g_letter = -1;

size_t characters(const std::string& text) {
    size_t count = 0;
    for (char c : text) {
        count += (static_cast<unsigned char>(c) & 0xC0) != 0x80;
    }
    return count;
}

void add(const std::string& utf8) {
    for (size_t i = 0; i < utf8.size(); i++) {
        unsigned char c = static_cast<unsigned char>(utf8[i]);
        if (c < 0x20 || c == 0x7F) {
            continue;
        }
        std::string piece(1, utf8[i]);
        if (c >= 0x80) {
            if (g_code) {
                continue;
            }
            while (i + 1 < utf8.size() && (static_cast<unsigned char>(utf8[i + 1]) & 0xC0) == 0x80) {
                piece.push_back(utf8[++i]);
            }
        } else if (g_code) {
            if (c == ' ' || c == '-') {
                continue;
            }
            piece[0] = static_cast<char>(std::toupper(c));
        }
        if (characters(g_text) >= g_limit) {
            return;
        }
        g_text += piece;
    }
}

const char* letters() {
    return g_code ? kCodeLetters : kNameLetters;
}

}

void begin(const std::string& text, size_t limit, bool code) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_text.clear();
    g_limit = limit;
    g_code = code;
    g_letter = -1;
    g_result = Result::Editing;
    add(text);
}

void cancel() {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_result = Result::Idle;
}

bool active() {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_result == Result::Editing;
}

bool key(int vk, bool repeat) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_result != Result::Editing) {
        return false;
    }
    if (vk == kBackspace) {
        chat::erase_last(g_text);
    } else if (vk == kReturn && !repeat) {
        g_result = Result::Done;
    } else if (vk == kEscape && !repeat) {
        g_result = Result::Cancelled;
    }
    return true;
}

bool text(const std::string& utf8) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_result != Result::Editing) {
        return false;
    }
    g_letter = -1;
    add(utf8);
    return true;
}

void paste(const std::string& utf8) {
    std::string clean = utf8;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_code) {
            clean = online::clean_code(utf8).empty() ? utf8 : online::clean_code(utf8);
            g_text.clear();
        }
    }
    text(clean);
}

void pick(int step) {
    std::lock_guard<std::mutex> lock(g_mutex);
    int count = static_cast<int>(std::char_traits<char>::length(letters()));
    g_letter = g_letter < 0 ? (step > 0 ? 0 : count - 1) : (g_letter + step + count) % count;
}

void add_picked() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_letter >= 0) {
        add(std::string(1, letters()[g_letter]));
    }
}

void erase() {
    std::lock_guard<std::mutex> lock(g_mutex);
    chat::erase_last(g_text);
}

void finish() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_result == Result::Editing) {
        g_result = Result::Done;
    }
}

Result take(std::string& out) {
    std::lock_guard<std::mutex> lock(g_mutex);
    out = g_text;
    Result result = g_result;
    if (result == Result::Done || result == Result::Cancelled) {
        g_result = Result::Idle;
    }
    return result;
}

std::string shown() {
    std::lock_guard<std::mutex> lock(g_mutex);
    std::string picked = g_letter >= 0 && characters(g_text) < g_limit ? std::string("[") + letters()[g_letter] + "]" : "_";
    return g_text + picked;
}

}
