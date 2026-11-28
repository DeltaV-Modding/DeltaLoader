// overlay.hpp - mod folders: the files of a mod are laid over the game's rom folder while the game runs, and taken away again afterwards.
//
//   <mods folder>\<ModName>\
//       MyMod.dll            (or in a sub folder dll\)  a mod for swinject (loaded into the game, as before)
//       Data\...             -> <game>\rom\data\...      the same structure as the original game
//       Meshes\...           -> <game>\rom\meshes\...
//       Graphics\...         -> <game>\rom\graphics\...
//       (any other top level folder that exists in rom, for example Audio, is treated in the same way)
//
// apply()   lays the files over rom. A file that is new is ADDED; a file that exists in rom (for example rom\meshes\island_22.mesh) is REPLACED:
//           the original is moved to <game>\.swoverlay\backup first. Everything is written to a journal BEFORE the first file is touched.
// restore() takes it all back: added files are deleted, replaced files get their original back, folders that were made are removed.
//
// What makes it safe (REPORT 3.123):
//  * the journal is on disk first (write-ahead) and the mod file is copied to a temporary name and renamed, so a file in rom is always
//    either the original, the mod's file or missing - never half written. If the game or the PC dies, the next apply() (or restore())
//    reads the journal and restores first. Nothing is ever lost "for good".
//  * SHA-256 of the original and of the installed file are in the journal. If a file in rom is neither (Steam updated the game while
//    the overlay was active, the user changed it), restore() does NOT overwrite it: the backup goes to .swoverlay\conflicts and a warning says so.
//  * a path of a mod can not leave rom (no "..", no drive letters, no links followed); only top level folders that exist in rom are used.
//  * with several mods the later one wins; every override is reported.
//  * it refuses to work while stormworks64.exe is running (files are locked, assets half loaded) unless told to.
//
// The functions have no dependency on the game's address map. The tests run on temporary folders.
#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace sw::overlay {

namespace fs = std::filesystem;

struct ModPack {
    std::string name;                    // the folder name
    fs::path dir;
    std::vector<fs::path> dlls;          // *.dll in the folder or in its dll\ sub folder
    std::vector<std::string> rom_dirs;   // top level folders of the mod (as spelled in the mod)
    std::size_t files = 0;               // files below those folders
};

struct Options {
    fs::path game_dir;                   // the folder with stormworks64.exe and the rom folder
    std::vector<fs::path> mod_roots;     // folders that contain mod folders
    std::vector<std::string> only;       // names of the mods to use, in this order; empty = all, alphabetical
    std::vector<std::string> subtrees;   // only files below these rom paths are laid (lower case, "graphics/shaders"); empty = all
    bool dry_run = false;
    bool allow_running = false;          // do not refuse while the game is running (for tests and for tools that know better)
};

enum class Kind { added, replaced };

struct Entry {
    Kind kind = Kind::added;
    std::string rel;                     // below rom, with forward slashes, the spelling of the game when the file existed
    std::string mod;
    std::string installed_sha;           // SHA-256 of the mod's file
    std::string original_sha;            // SHA-256 of the replaced file (replaced only)
};

struct Report {
    bool ok = false;
    std::string error;
    std::vector<std::string> notes;
    std::vector<std::string> warnings;
    std::vector<Entry> entries;
    std::size_t added = 0, replaced = 0;        // apply
    std::size_t restored = 0, removed = 0, kept = 0;   // restore: originals put back, mod files removed, files left alone (conflicts)
    bool active = false;                        // status: an overlay is installed (a journal exists)
};

// The mods in the given folders (a folder that has a dll or at least one file below a rom folder).
std::vector<ModPack> discover(const std::vector<fs::path>& roots, const std::vector<std::string>& only, std::vector<std::string>* warnings = nullptr);

// Lays the mods over rom. Restores an old, unfinished overlay first.
Report apply(const Options& options);

// Takes the overlay away. Nothing to do (ok, nothing changed) when there is no journal.
Report restore(const fs::path& game_dir, bool allow_running = false);

// Reads the journal.
Report status(const fs::path& game_dir);

// True while stormworks64.exe runs.
bool game_running();

// The folder where the journal and the backups live.
fs::path state_dir(const fs::path& game_dir);

}  // namespace sw::overlay
