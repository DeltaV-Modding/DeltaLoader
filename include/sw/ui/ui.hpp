// ui.hpp - add something to the main menu of the game, by name.
//
// A modder should not need to know what a vtable, an anchor field or a
// child list is. This header is the whole interface:
//
//   #include "sw/ui/ui.hpp"
//
//   void sw_mod_start() {
//       // A text in the bottom right corner of the main menu.
//       sw::ui::main_menu::add_text("My mod 1.0", sw::ui::Anchor::bottom_right);
//
//       // A button that calls a function of the mod.
//       sw::ui::main_menu::add_button("Hello", "warning", sw::ui::Anchor::top_left,
//                                     &on_hello, nullptr);
//   }
//
// What happens behind it: the mod waits until the main menu exists,
// builds the element with the factory of the game itself (the same one the
// game builds its own buttons with), and builds it again when the player
// returns to the menu. Nothing is written to the game before the byte
// signature of the factory has been checked (sw::protos::bind).
//
// Limits that stay:
//   * x64 only. Under 32 bit every call returns false.
//   * add_text makes a real text element (c_ui_element_text), the one the
//     game builds its loading screen text with; add_button makes a button.
//   * The icon is a name from the icon atlas of the game ("warning",
//     "wrench", "save", "load", "cube_wrench", ...). Own images do not
//     exist.
//   * A callback runs in the thread of the game: keep it short.
//   * Position is in the units of the game menu, relative to the anchor
//     (x to the right, y upwards).
#pragma once

#include <cstddef>

// See also sw/views.hpp for reading and moving elements that exist already.
namespace sw::ui {

// Where the element sits. x and y are an offset from this point.
enum class Anchor {
    top_left = 0,
    top_center = 1,
    top_right = 2,
    middle_left = 3,
    center = 4,
    middle_right = 5,
    bottom_left = 6,
    bottom_center = 7,
    bottom_right = 8,
};

// Called when the player releases the button.
using ClickCallback = void (*)(void* user);

namespace main_menu {

// Shows a TEXT in the main menu: a real text element of the game (no button, no
// icon, nothing to click). width and height are the box of the text in menu
// units, color is ARGB (the default is the grey of the game's own texts).
// Returns false if the layer cannot work (32 bit, or the game functions do not
// match).
bool add_text(const char* text, Anchor anchor = Anchor::bottom_right, float x = 0.0f,
              float y = 0.04f, float width = 0.8f, float height = 0.14f,
              unsigned color = 0xFFE6E6E6u);

// Shows a button. The callback may be null.
bool add_button(const char* text, const char* icon, Anchor anchor, ClickCallback callback,
                void* user, float x = 0.0f, float y = 0.0f);

// Removes everything this mod added to the menu (the elements disappear
// with the next menu, the callbacks are released at once). The skeleton
// of the mod calls this on unload.
void clear();

// The number of elements that are registered (not necessarily built yet).
std::size_t count();

}  // namespace main_menu
}  // namespace sw::ui
