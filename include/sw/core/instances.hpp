// instances.hpp - list the living objects of a class.
//
//   sw::Instances::track("c_scene_ropes", err);       // record from now on
//   for (auto obj : sw::Instances::list("c_scene_ropes")) { ... }
//
// How it works: track() hooks all constructors of the class and remembers
// every new object. Objects that were created BEFORE track() are missing -
// so load the mod early (or reload the scene).
//
// "Still alive?" is a check, not knowledge: the destructor is not mapped.
// list() keeps an object as long as its memory is readable and its vptr
// points to a known vtable of the game. A freed block that by chance
// contains an object with a vtable again can slip through. Therefore check
// an object with Runtime::is_instance_of() or class_of() before using it.
//
// Derived classes run through the constructor of the base class and
// therefore also appear in their list - class_of() names the real class.
#pragma once

#include "sw/core/hook.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace sw::Instances {

// Starts recording. A repeated call for the same class is harmless.
HookStatus track(std::string_view cls, std::string& error);

// Stops recording and forgets the list.
void untrack(std::string_view cls);

// Objects of the class. only_alive=true filters as described above.
std::vector<std::uintptr_t> list(std::string_view cls, bool only_alive = true);

// Count like list(cls, true).size().
std::size_t count(std::string_view cls);

// All observed classes.
std::vector<std::string> tracked();

// Called when the mod is unloaded (sw/mod.hpp); deletes all lists.
void clear();

}  // namespace sw::Instances
