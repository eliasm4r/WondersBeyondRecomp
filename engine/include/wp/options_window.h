#pragma once

#include <string>

#include "wp/options.h"

namespace wp::options {

bool menu_open();
bool menu_capturing();
void toggle_menu(void* window);
void set_title_screen(bool on);
bool title_screen();
bool open_online_from_title(void* window);
std::string menu_key(void* window, unsigned key, bool repeat);
std::string menu_wheel(void* window, int delta);
std::string menu_click(void* window, int x, int y, bool right);
void menu_hover(void* window, int x, int y);
// The mouse moved with the left button held: drags a slider.
std::string menu_drag(void* window, int x, int y);
bool menu_covers(void* window, int x, int y);
bool menu_slider_at(void* window, int x, int y);
std::string poll_gamepads(void* window);
void refresh_menu(void* window);
Client client_area();
Image render(const Menu& menu, const Client& client);
Image render_titlebar(int width, int height, const std::string& title, int hover, int pressed, bool maximized, bool focused);

}
