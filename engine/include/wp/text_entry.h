#pragma once

#include <cstddef>
#include <string>

namespace wp::entry {

enum class Result { Idle, Editing, Done, Cancelled };

void begin(const std::string& text, size_t limit, bool code);
void cancel();
bool active();
bool key(int vk, bool repeat);
bool text(const std::string& utf8);
void paste(const std::string& utf8);
void pick(int step);
void add_picked();
void erase();
void finish();
Result take(std::string& out);
std::string shown();

}
