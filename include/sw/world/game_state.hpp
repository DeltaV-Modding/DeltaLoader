// game_state.hpp - the application states of the game (splash, menu, game, component editor, tile editor), the
// state machine that switches between them, and a way to watch it.
//
// What is proven (REPORT 3.117; static, checked on the file by work/gen_game_state.js):
//
//  * There are FIVE application states. The factory (c_application vtable slot 17, 0x8978c0) takes
//    (manager, engine, id) and builds the object; the compare chain on the id and the constructors give
//    (every class name is proven by the RTTI of the vtable the constructor stores):
//
//      id 1  c_application_state_splash_screen      id 2  c_application_state_menu
//      id 3  c_application_state_game               id 4  c_application_state_component_editor
//      id 5  c_application_state_tile_editor
//
//    The menu (vf22, 0x840b50) requests 5 (tile editor), 4 (component editor) and 6 (event 9) in three switch cases. Id 6 = EXIT:
//    the factory returns 0, the task bodies skip a null state, phase 2 makes current = pending = 0 and the loop test 0x89c630 (current and pending both 0) ends the program. The stores for 4 and 6 use a register, so they are
//    read from the decompiler order, not from an immediate (game_state.tsv marks them).
//  * The state manager is the object at engine + 0x13d0 (thunk 0x89c620 adds it and jumps to the update
//    0x8e08d0). It is not a global: the engine object lives in the main function. Its fields: request id
//    +0x10 (0 = none), active/requested id +0x4eb0, dirty flag +0x4eb4, current state object +0x9a20, pending
//    state +0x9a28, the transition object (c_application_transition) +0x9a30, phase +0x9a50 (0..4).
//  * A state is requested by writing the triple  [data+8] = id, [data+0x4ea8] = id, [data+0x4eac] = 1
//    (data = manager + 8). 15 sites with an immediate id are listed in game_state.tsv. The update takes the
//    request, calls the factory (the "switch function"), unloads the old state on a worker thread
//    (thread_task_state_destroy -> state slot 3), builds the new one on a worker thread
//    (thread_task_state_create -> state slot 2), then calls slot 1 (enter) on the main thread: phase 4.
//  * The roles of the state vtable slots (the same layout in all five): 0 destructor, 1 enter, 2 load,
//    3 unload, 5 fixed step tick (16 ms), 6 update, 7 draw. Slots 15..21 receive the input forwarded by the
//    manager (c_application slots 7..13, fed by the platform input pump 0x9495c0); only slot 15 is implemented (menu 0x8409d0, game 0x84f230), 16..21 are the empty stub 0x8fce0 in all states; the device behind each slot is NOT proven (argument shapes are in game_state.tsv).
//  * The world: c_game_state_simulation (vtable 0xb1b778) is built by the game state (slot 2, allocation
//    0x3f00, stored at game_state + 0xce190). game_state_load_world (0x7a2e40) is its vtable slot 1. The game
//    mode (0..9) is stored by game_state_set_mode at mode_object + 0x58 (mode_object = game_state + 0xce150).
//
// What is NOT proven: the meaning of the modes 0..9 beyond what REPORT 3.55 says; the callers of
// game_state_load_world (no call of vtable slot 1 was found in enter/update/load/unload); the input devices of slots 15..21. How the
// 'new game', 'load save' and 'back to menu' commands reach the request is only known for the sites in
// game_state.tsv (back to the menu = id 2 from the game update 0x84d380 and 0x84f550, 0x851860).
//
//   #include "sw/world/game_state.hpp"
//
//   sw::state::watch();                                   // once, in the game process
//   sw::state::Id now = sw::state::current();             // Id::none until the manager has been seen (one frame)
//   sw::state::on_change([](const sw::state::Change& c, void*) { ... }, nullptr);
//   for (const char* n : sw::state::names()) ...
//
// The callbacks run on the main thread of the game, inside the hook. The hooks only READ their arguments.
// Everything fails closed: false / Id::none / nullptr when the game does not match or this is the 32 bit build.
#pragma once

#include "sw/generated/game_state.hpp"

#include <cstdint>
#include <vector>

namespace sw::state {

enum class Id : std::uint8_t {
    none = 0,
    splash_screen = 1,
    menu = 2,
    game = 3,
    component_editor = 4,
    tile_editor = 5,
    exit = 6,   // no state object exists: the factory returns 0, the run loop ends (REPORT 3.118 follow-up)
};

// The phase of the state machine (manager + 0x9a50).
enum class Phase : std::uint8_t {
    unloading = 0,   // the old state is unloaded on a worker thread
    waiting = 1,     // waiting for the transition object; then the new state is created
    loading = 2,     // the new state is built on a worker thread
    finishing = 3,   // the loading screen finishes, then the state is entered
    running = 4,     // tick / update / draw run on the current state
    unknown = 255,
};

enum class ChangeKind : std::uint8_t {
    requested,       // the factory was called: a new state is being created (the switch function)
    became_current,  // the pointer of the current state changed to another class (seen once per frame)
};

struct Change {
    ChangeKind kind;
    Id from;         // the state that was current
    Id to;           // requested: the id given to the factory; became_current: the new state
    void* manager;
};

enum class WorldEvent : std::uint8_t {
    load,            // game_state_load_world is entered; object = the c_game_state_simulation
    unload,          // the game state is unloaded (slot 3); object = the game state
};

using ChangeCallback = void (*)(const Change& change, void* user);
using WorldCallback = void (*)(WorldEvent event, void* object, void* user);

// ---- tables (no game needed) ----------------------------------------------------------------
const StateInfo* find(Id id);
const StateInfo* find(const char* name);              // "menu", "game", ...
const StateInfo* find_class(const char* class_name);  // the RTTI name
const char* to_string(Id id);                         // "menu", ..., "none"
const char* to_string(Phase phase);
std::vector<const char*> names();                     // the short names, in id order
std::size_t count();

// ---- watching (needs the game) --------------------------------------------------------------
// Installs the hooks on the state machine update and on the factory. False if the game does not match,
// the 32 bit build, or a hook cannot be placed.
bool watch();
// Removes the callbacks of this module (the hooks stay until Hook::remove_all).
void unwatch();

// The state manager, seen by the update hook; nullptr before the first frame after watch().
void* manager();
// The class of an object by its vtable: Id::none if it is not a state object.
Id identify(const void* state_object);
// The state object that is current now (manager + 0x9a20), nullptr if unknown.
void* current_object();
Id current();
// The last id that was requested (manager + 0x4eb0); it equals current() once the change is complete.
Id requested();
Phase phase();
bool running();                                       // phase() == Phase::running

// Calls `callback` for every change. False before watch().
bool on_change(ChangeCallback callback, void* user);

// Calls `callback` when the world is loaded / the game state is unloaded. Installs two more hooks.
bool on_world(WorldCallback callback, void* user);

}  // namespace sw::state
