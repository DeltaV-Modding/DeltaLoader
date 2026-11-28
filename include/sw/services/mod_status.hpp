// mod_status.hpp - the health of a mod in a structured form, readable by other mods and the menu (todo D1, REPORT 3.232).
//
// A mod says how it is: ok, problem (it runs, with less than it should) or blocked (it does nothing: the game does not match,
// a provider mod is missing, a check refused), with a short message and up to 16 features that each have their own state:
//
//   sw::mod_status::set(sw::mod_status::Level::ok, "physics step 1/120 s");
//   sw::mod_status::feature("clouds", sw::mod_status::Level::problem, "the second cloud field was not found");
//
// The skeleton (mod.hpp) sets it by itself where it decides: "blocked: the game does not match the mapping" when the mod is not
// started, "ok: running" when sw_mod_start() begins, "blocked: <exception>" when it throws. Every mod built with SW_MOD exports
// swmod_status(block, size): a plain C structure, no STL object crosses a DLL, so a mod of another compiler version can read it.
// loaded() walks the modules of the process and asks every one that exports it; it is safe from any thread (each mod copies its
// state under its own lock). Nothing here touches the game.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace sw::mod_status {

enum class Level : std::int32_t { unknown = -1, ok = 0, problem = 1, blocked = 2 };
const char* level_name(Level level);

inline constexpr std::uint32_t kBlockVersion = 1;
inline constexpr std::size_t kMaxFeatures = 16;
inline constexpr std::size_t kMessage = 128;
inline constexpr std::size_t kName = 48;

// The C block of swmod_status (version 1). `size` is set by the caller; a mod fills at most that many bytes.
struct BlockFeature {
    char name[kName];
    std::int32_t level;
    char message[kMessage];
};
struct Block {
    std::uint32_t size;
    std::uint32_t version;
    std::int32_t level;
    char message[kMessage];
    std::uint32_t feature_count;
    BlockFeature features[kMaxFeatures];
    std::uint64_t serial;   // grows with every change
};

// ---- the mod's own state (this DLL) ----
void set(Level level, const char* format, ...);
// A feature by name (replaced when it is there; the 17th new name is dropped).
void feature(const char* name, Level level, const char* format, ...);
void clear_features();
Block snapshot();
// The worst of the mod's level and its features' levels (what a menu shows as one colour).
Level overall(const Block& block);

// ---- other mods of the process ----
struct Feature {
    std::string name, message;
    Level level = Level::unknown;
};
struct Report {
    std::string mod;    // swmod_name()
    std::string dll;    // file name of the module
    Level level = Level::unknown;
    Level worst = Level::unknown;
    std::string message;
    std::vector<Feature> features;
    std::uint64_t serial = 0;
};
std::vector<Report> loaded();
bool query(const char* mod, Report& out);
// One line for a log or a label: "name: ok - message (2 features, 1 problem)".
std::string line(const Report& report);

// Reads a block given by a module's swmod_status export (used by loaded(); also for tests).
using ExportFn = int (*)(void* block, unsigned size);
bool read_export(ExportFn fn, Report& out);

namespace detail {
int export_status(void* block, unsigned size);   // what swmod_status of SW_MOD calls
}

}  // namespace sw::mod_status
