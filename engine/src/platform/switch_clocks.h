#pragma once

namespace wp::switch_clocks {

/// Asks the system for the graphics clock the build was made for, if any, and writes down what it runs at.
void start();
/// Writes the clocks and the way the console is used to the log when they changed.
void report();

}
