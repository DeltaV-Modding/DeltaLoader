// services.hpp - mods that need other mods, and mods that offer functions to other mods (todo D4, REPORT 3.232).
//
// Dependencies. The loaders (launcher, `swinject load`, `swinject server run`) load mods in the order of their list, so a mod
// cannot rely on its provider being there first. A dependent says what it needs at the start of sw_mod_start():
//
//   if (!sw::services::require("ebw", 10000)) return;   // waits up to 10 s; on failure the mod is "blocked: needs ebw"
//
// require() waits (polling every 100 ms) until a loaded module says swmod_name() == "ebw" and its status (mod_status.hpp) is not
// blocked; when the time
// is up the mod's own status becomes blocked with the reason, which the menu and the logs show.
//
// Services. A provider offers a versioned table of C functions under a name; a consumer asks for it with the lowest version it
// can use. Only C types cross the DLL boundary (no std::string, no std::vector, no exceptions): a service is a struct of plain
// function pointers and numbers that the provider keeps alive (a static).
//
//   // provider                                         // consumer
//   struct WeatherV1 { float (*wind)(); };              auto* w = sw::services::get_as<WeatherV1>("weather", 1);
//   static const WeatherV1 kWeather{&my_wind};          if (w) sw::mod::log("%f", w->wind());
//   sw::services::provide("weather", 1, &kWeather);
//
// A provider withdraws its services in sw_mod_stop() (the skeleton does it after sw_mod_stop() as well). A consumer must not keep
// the pointer across a reload of the provider: get it again (it is a walk of the module list) or check alive().
#pragma once

#include <cstdint>

namespace sw::services {

inline constexpr unsigned kMaxServices = 32;

// ---- provider ----
// False when the name is empty or longer than 47 characters, or 32 services are already offered by this mod.
bool provide(const char* name, std::uint32_t version, const void* table);
void withdraw(const char* name);
void withdraw_all();

// ---- consumer ----
// The table of the first loaded mod that offers `name` with a version >= min_version (its version in *version).
const void* get(const char* name, std::uint32_t min_version, std::uint32_t* version = nullptr);
template <class T>
const T* get_as(const char* name, std::uint32_t min_version, std::uint32_t* version = nullptr) {
    return static_cast<const T*>(get(name, min_version, version));
}
bool alive(const char* name, const void* table);

// ---- dependencies ----
// Waits (polling every 100 ms) until mod `mod` is loaded and not blocked; call it from sw_mod_start(), not from a game callback.
bool require(const char* mod, unsigned timeout_ms);
// The same for a service; *table receives it.
bool require_service(const char* name, std::uint32_t min_version, unsigned timeout_ms, const void** table);
// Is a mod of that swmod_name() loaded in this process (any state)?
bool loaded(const char* mod);

namespace detail {
const void* export_service(const char* name, unsigned min_version, unsigned* version);   // what swmod_service of SW_MOD calls
}

}  // namespace sw::services
