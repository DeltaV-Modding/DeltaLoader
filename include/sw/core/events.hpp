// events.hpp - the events of the game, addressed by name.
//
// The game calls the callbacks of the Lua workspace (onCreate, onTick,
// onDraw, onPlayerJoin, ...) whenever something happens. The mapping
// knows the dispatcher of every one of them. A mod reacts to an event
// by name:
//
//   std::string error;
//   sw::events::on("onTick", &my_callback, nullptr, error);
//
// instead of hooking an address:
//
//   rt.hook_rva(0x32f0f0, &my_callback, nullptr, error);
//
// Limits that stay:
//   * The callback runs in the thread of the game, in the middle of its
//     code: it has to be short, must not block and must not throw.
//   * Some names share one dispatcher (onObjectLoad, onObjectUnload,
//     onVehicleLoad and onVehicleUnload use the same one). A hook on
//     the dispatcher fires for all of them; the callback cannot tell
//     them apart - the name of the event is not passed.
//   * The arguments of the event are not mapped yet. The dispatcher
//     receives the Lua state of the game; that is what "self" is.
#pragma once

#include "sw/core/hook.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace sw::events {

// Callback on the event.
//   self = the first argument of the dispatcher (the Lua state)
//   user = the pointer that was passed to on()
using EventCallback = void (*)(void* self, void* user);

// Hooks an event. The name is the name of the callback of the game
// ("onTick", "onPlayerJoin", "onCreate", ...). Several callbacks per
// event are possible.
HookStatus on(std::string_view name, EventCallback callback, void* user,
              std::string& error);

// Removes one callback of an event again.
bool off(std::string_view name, EventCallback callback, void* user,
         std::string& error);

// The names of all known events.
std::vector<std::string> names();

// The names of the events that have a callback at the moment.
std::vector<std::string> active();

// Removes every callback of every event. The skeleton of the mod does
// that anyway when the mod is unloaded (sw/mod.hpp).
void clear();

}  // namespace sw::events
