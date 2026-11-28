// input.hpp - player input of the game: the key and mouse callbacks, the key names, the table of actions.
//
// What is proven (REPORT input chapter; static, checked on the file by work/gen_input.js):
//
//  * The game links GLFW statically. The window procedure (0x94b90) calls the callbacks that are stored in the
//    GLFW window at +0x2c0..+0x340. The game installs FIVE of its own in one function (0x1bd3f0): key (0x1bc790,
//    window+0x328), char (0x1bcf80, +0x330), cursor position (0x1bd000, +0x310), mouse button (0x1bd0d0, +0x308) and
//    scroll (0x1bd210, +0x320). No joystick / gamepad callback is installed.
//  * The callbacks write into the platform object (the object found at GLFW window +0x20, class mm_platform):
//    four ring buffers (typed chars, key down/up events, key repeats, mouse button events), the mouse button state
//    bytes, the cursor in -1..1 and the cursor / scroll accumulators. Offsets: see the table in input.tsv ("field").
//  * The key callback turns the GLFW key into the game key code 0..104 with a byte table (0x1bce3c) and a
//    switch; 105 game keys have names (function 0x212460: "space", "a", "f1", "lshift", "num enter", ...). Keys that
//    are not in the table are dropped.
//  * The key bindings are 134 actions with ids 1..134 ("action_jump", "action_axis_move_x", "action_hotkey_7", ...),
//    built by one function (0x213e30). The default keyboard key and the default pad button are constants stored
//    by that function; the names are strings of the file.
//  * DirectInput (dinput8.dll) and XInput (xinput1_4 ... 1_1.dll) are NOT imported. GLFW loads them with
//    LoadLibraryA in 0x91410 (the only references to those strings).
//
//  * (follow-up, REPORT 3.120a) The actions live in ONE global table of 135 entries of 0x58 bytes (RVA 0xd07a80, handed out by
//    the accessor 0x21abb0). The CURRENT binding of an entry is in the entry: keyboard key +0x28 (game key code, 106 = none),
//    mouse button +0x30 (0..7, 9 = none), controller button +0x38 (49 = none), controller index +0x40 (-1 = none), controller
//    axis +0x48 (-1 = none); +0x2c/+0x34/+0x3c/+0x44/+0x4c are the defaults (the reset function 0x278840 copies them back).
//    binding() reads those with checked memory reads.
//  * The game has NO central "pressed" state per action. Each screen / game state receives the key events (the platform
//    dispatcher 0x9495c0 drains the rings once per frame and calls the application, which forwards to the active state) and
//    compares the key with the entries itself, setting its own flags (e.g. 0x8266a0, 0x7f1810, 0x7b2110, and for the controller
//    0x7b2ed0 -> 0x9473a0). So is_down(action) here is DERIVED: the current binding of the entry plus GLFW's own key / mouse
//    button state. It does not know about the game state that gates an action (menus, text input).
//
// What is NOT proven:
//  * Per-action pressed flags, edges (was_pressed) and analog values (axis): they are scattered over the handlers of each
//    state and not centralised, so they are not offered. Controller buttons and axes are not offered either: the joystick
//    state sits in the GLFW joystick structure and in the 12 byte ring at platform+0xcf8; the binding is readable, the state is
//    not wired here. The names of the group_raw numbers are inferred from the members of each group (the numbers are proven).
//  * The two flag bytes +0x50/+0x51 of an entry.
//
//   #include "sw/ui/input.hpp"
//   std::string name = sw::input::key_name(22);                  // "a"
//   const auto* a = sw::input::find_action("action_jump");      // id 16
//   sw::input::watch();                                          // once
//   sw::input::on_key(my_callback, nullptr);                     // sees every key event, read-only
//
// The callbacks run on the thread of the game, before the game callback. They cannot change the event.
// No input is simulated or injected here.
#pragma once

#include "sw/generated/input.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace sw::input {

// ---- tables (no game needed) -----------------------------------------------------------------------------------
std::vector<const ActionInfo*> actions();                         // all 134, sorted by id
const ActionInfo* find_action(std::uint16_t id);
const ActionInfo* find_action(const char* name);                  // "action_jump"

// Name of a game key code 0..104 ("a", "space", "lshift"); "invalid_key" for anything else (like the game).
const char* key_name(int game_key);
// GLFW key code (GLFW_KEY_A = 65 ...) -> game key code, -1 if the key callback of the game drops that key.
int game_key_from_glfw(int glfw_key);
// Game key code -> GLFW key code, -1 if no GLFW key maps to it.
int glfw_key_from_game(int game_key);
// Name of the default key of an action ("" when the table carries none; the game's 106 = "none" gives "").
const char* default_key_name(const ActionInfo& action);

// Entry 0 of the table (action_axis_ui_navigate_x) is not in actions() (those keep ids 1..134); find_action(0) returns it.

// ---- the live game: bindings ---------------------------------------------------------------------------------------
// The current binding of an action, raw values of the entry (REPORT 3.120a). none: key 106, mouse 9, pad_button 49, pad_controller -1, pad_axis -1.
struct Binding { int key; int mouse; int pad_button; int pad_controller; int pad_axis; };
// Reads the entry of the action from the table of the game. False when the runtime is not attached, the table is not built
// yet or does not look like the table (every entry id 0..134 in place, the name of the entry equals the name of the action).
bool binding(const ActionInfo& action, Binding& out);
bool binding(const char* action_name, Binding& out);
// Name of the current keyboard binding ("space", "" when unassigned or not readable).
const char* binding_key_name(const ActionInfo& action);
// Derived state: true in down when the key or the mouse button of the CURRENT binding is held according to GLFW's state. False (return)
// when nothing is readable. Controller bindings are not looked at. Keyboard state is the window's own, not the game's gated state.
bool is_down(const ActionInfo& action, bool& down);
bool is_down(const char* action_name, bool& down);
// The actions whose current keyboard binding is this game key (several actions can share one key). Needs the table.
std::vector<const ActionInfo*> actions_for_key(int game_key);

// ---- the live game (needs the runtime) -------------------------------------------------------------------------
// Prepares the hooks. False if the runtime is not attached or this is the 32 bit build.
bool watch();
void unwatch();

// action: 0 release, 1 press, 2 repeat. game_key is -1 for a key the game drops. window is the GLFWwindow*.
using KeyCallback = void (*)(int glfw_key, int game_key, int action, void* window, void* user);
using CharCallback = void (*)(std::uint32_t codepoint, void* window, void* user);
// button: GLFW mouse button 0..7 (0 left, 1 right, 2 middle), action 0 release / 1 press.
using MouseButtonCallback = void (*)(int button, int action, void* window, void* user);

// One callback of each kind (a second call replaces the first). False before watch() or when the hook is refused.
bool on_key(KeyCallback callback, void* user);
bool on_char(CharCallback callback, void* user);
bool on_mouse_button(MouseButtonCallback callback, void* user);

// The GLFW window and the platform object (nullptr until the window exists; checked: window +0x20 and
// platform +0xd38 point at each other).
void* glfw_window();
void* platform();

// Safe reads of the state the game callbacks keep (false when not readable / no window).
bool mouse_down(int button, bool& down);                          // button 0..7
bool cursor_ndc(float& x, float& y);                              // -1..1 over the window client area
bool glfw_key_state(int glfw_key, std::uint8_t& raw);             // GLFW's own state byte of the window (0 = up)
// Number of events waiting in a ring buffer of the platform (the game drains them once per frame).
enum class Ring { chars, key_events, key_repeats, mouse_events };
bool queued(Ring ring, std::uint32_t& count);

}  // namespace sw::input
