// mod.hpp - skeleton for own mods.
//
// A mod is a DLL that swinject loads into the running game. With this
// header you only have to write two functions:
//
//   #include "sw/core/mod.hpp"
//
//   SW_MOD("my_mod")
//
//   void sw_mod_start() {           // runs in its own thread
//       sw::mod::log("Hello from the game!");
//       while (sw::mod::sleep(1000)) {
//           // ... do something every second, until the mod is unloaded
//       }
//   }
//
//   void sw_mod_stop() {            // before unloading (hot reload)
//   }
//
// The skeleton takes care of:
//   * Version check (SHA-256 + 194 signatures). If the game does not match,
//     sw_mod_start() is NOT called - unless the mod says SW_MOD_ANY_GAME() (below).
//   * Console window and log file (%TEMP%\stormworks_mods.log).
//   * Clean unloading for hot reload: swinject calls swmod_shutdown(),
//     the skeleton ends the thread, calls sw_mod_stop(), removes ALL hooks
//     of the mod and waits until no game thread is inside a callback any
//     more. Only then the DLL is freed.
//
// A mod that needs no address of the game (it finds what it changes by itself, e.g. by scanning the code) can say
//
//   SW_MOD("my_mod")
//   SW_MOD_ANY_GAME()
//
// Then it also starts on a game build the mapping does not know (after a game update): swinject loads it there - and
// ONLY such mods - once it has found the network version text of that build by its content and made it the modded one
// (a modded game must never join a vanilla server; if the text is not found exactly once, nothing is loaded). Inside
// the mod sw::mod::mapped() tells whether the mapping fits: when it is false, sw::mod::rt() is NOT attached and no RVA
// of the headers may be used. On the build of the mapping the mod runs like every other (mapped() is true).
//
// Inside the mod the whole library is available:
//   sw::mod::rt()       -> sw::Runtime (addresses, read, write, hooks)
//   sw::Instances       -> living objects of a class
//   sw::console         -> output
//   sw::map             -> the mapping (kApi, kClasses, kClassCtors, ...)
//   sw::mod_status      -> the mod's health for the menu and other mods (ok / problem / blocked, features)
//   sw::services        -> require another mod, offer or use a versioned table of C functions
#pragma once

#include "sw/core/console.hpp"
#include "sw/core/instances.hpp"
#include "sw/services/mod_status.hpp"
#include "sw/core/runtime.hpp"
#include "sw/services/services.hpp"

#include <cstdarg>

// To be written by the mod (see above).
void sw_mod_start();
void sw_mod_stop();

namespace sw::mod {

// false as soon as the mod should be unloaded. Loops in sw_mod_start()
// must check this regularly.
bool running();

// Waits ms milliseconds. Returns false if unloading begins in the
// meantime - then leave sw_mod_start().
bool sleep(unsigned ms);

// true when the game is the build of the mapping (rt() is attached, every RVA of the headers is right). Only a mod with
// SW_MOD_ANY_GAME() can ever see false.
bool mapped();

// The runtime of the game (already connected and checked).
Runtime& rt();

// Name from SW_MOD(...).
const char* name();

// Output into the console window and into the log file, with line end.
void log(const char* format, ...);

namespace detail {
int dll_main(void* module, unsigned long reason, const char* name);
unsigned long shutdown();
}  // namespace detail

}  // namespace sw::mod

// On x86 the compiler decorates __stdcall exports (_swmod_shutdown@4);
// SW_EXPORT_PLAIN additionally creates the undecorated name.
#if defined(_M_IX86)
#define SW_EXPORT_PLAIN(name, bytes) \
    __pragma(comment(linker, "/EXPORT:" #name "=_" #name "@" #bytes))
#else
#define SW_EXPORT_PLAIN(name, bytes)
#endif

// Marks a mod that needs no address of the game: it starts on any build (see the top of this file). swinject reads
// the export swmod_any_game from the DLL file before it loads it on a build the mapping does not know.
#define SW_MOD_ANY_GAME() \
    extern "C" __declspec(dllexport) int swmod_any_game() { return 1; }

// Exports that swinject uses for detection and unloading, and the DLL
// entry point.
#define SW_MOD(NAME)                                                                   \
    SW_EXPORT_PLAIN(swmod_shutdown, 4)                                                 \
    extern "C" __declspec(dllexport) const char* swmod_name() { return NAME; }             extern "C" __declspec(dllexport) int swmod_status(void* block, unsigned size) {            return ::sw::mod_status::detail::export_status(block, size);                       }                                                                                      extern "C" __declspec(dllexport) const void* swmod_service(const char* service,                                                                   unsigned min_version,                                                                  unsigned* version) {            return ::sw::services::detail::export_service(service, min_version, version);      }                                                                                  \
    extern "C" __declspec(dllexport) unsigned long __stdcall swmod_shutdown(void*) {   \
        return ::sw::mod::detail::shutdown();                                          \
    }                                                                                  \
    extern "C" int __stdcall DllMain(void* module, unsigned long reason, void*) {      \
        return ::sw::mod::detail::dll_main(module, reason, NAME);                      \
    }
