#pragma once

#include <cstdint>

// The Switch 2's screen: size, refresh rate, and moving the picture between the built-in screen and the TV.
namespace wp::switch_display {

/// Prepares the window for Vulkan or OpenGL and returns it. Main thread, before the graphics card is opened.
void* open_window();
/// Notices docking and the refresh rate. Main thread, a few times a second.
void watch();
/// Whether the console was docked or undocked since the last call.
bool take_move();
/// Puts the picture on the screen now in use. Graphics thread, while no picture is being shown.
void move_picture();
/// Whether the picture goes to the TV. The graphics card is clocked much higher then.
bool docked();
/// The refresh rate of the screen in use, 60 or 120; 60 until it is known.
int refresh_hz();

}
