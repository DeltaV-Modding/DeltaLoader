// console.hpp - output from a mod: own console window + log file.
//
//   sw::console::open("My Mod");            // open the window (once)
//   sw::console::print("Hello %s, %d\n", name, 42);
//
// Every line additionally lands in %TEMP%\stormworks_mods.log - even if no
// window is open. Texts are UTF-8, so non-ASCII characters show up
// correctly.
//
// Caution: the console window belongs to the game process. Closing it would
// end the game on Windows. open() therefore removes the close button; to
// quit, close the game normally.
#pragma once

#include <string>
#include <string_view>

namespace sw::console {

// Title of the console window. It is written once because `swinject console`
// looks the window up by this title to show it again after the launcher hid
// it.
inline constexpr std::string_view kWindowTitle = "Stormworks Mods";

// Opens the console window (or uses an already existing one, for example
// that of another mod). Returns false if Windows does not provide one; the
// log file works anyway.
bool open(std::string_view title = kWindowTitle);

// Writes text unchanged (UTF-8) - into the window, if open, and into the
// log file.
void write(std::string_view utf8);

// Live display: redraws the text from the top left and clears the rest of
// the window - for dashboards that update every second.
// Goes ONLY into the window, not into the log file (otherwise it would
// overflow). Without an open window nothing happens.
void draw(std::string_view utf8);

// printf-like output with a timestamp and the mod name in front.
void print(const char* format, ...);

// Prefix for print(), normally the mod name (set by sw/mod.hpp).
void set_prefix(std::string_view prefix);

// Path of the log file (%TEMP%\stormworks_mods.log).
std::string log_path();

}  // namespace sw::console
