// vfs.hpp - a virtual file system for the game: the files of mod folders appear in the game's rom folder, but nothing is written to disk.
//
//   <mods folder>\<ModName>\Data\...      the game sees it as   <game>\rom\data\...
//   <mods folder>\<ModName>\Meshes\...                          <game>\rom\meshes\...
//   <mods folder>\<ModName>\Graphics\...                        <game>\rom\graphics\...
//
// How (REPORT 3.125). The game imports its file functions from KERNEL32 (CreateFileW/A, GetFileAttributesExW, FindFirstFileW/ExW, FindNextFileW,
// FindClose) and its C runtime is linked statically, so fopen and ifstream end in the same imports. install() replaces those entries in the IMPORT
// TABLE of the game's executable (not code: no bytes of any function are changed, and uninstall() puts the entries back):
//  * a file that is opened for reading below <game>\rom is taken from a mod folder when one has it (the last mod wins), otherwise from rom;
//  * GetFileAttributesExW answers for a mod's file or folder as well, so "exists" and the size are true;
//  * a folder listing (FindFirstFile...) below rom is MERGED: the real entries plus the entries of the mod folders, each name once, the mod's data wins.
//    A folder that exists only in a mod (rom\meshes\betterspace) is listed as well.
// Writes are never redirected; a mod can not change a file of rom this way. rom stays vanilla at every moment, so a crash, a Steam update or
// "verify game files" has nothing to repair.
//
// Limits: only what the game's own import table reaches (a DLL such as OpenAL that opens files itself is not redirected); files that the game
// has already read before install() are not read again; *.placeholder files, desktop.ini and Thumbs.db of a mod folder are not shown.
//
// install() needs no game address and no map: it works on the module's PE headers in memory. The test patches the table of the test program itself.
#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace sw::vfs {

namespace fs = std::filesystem;

struct Config {
    fs::path rom;                    // <game>\rom
    std::vector<fs::path> roots;     // the mod folders; the LAST one wins
};

// Replaces the import table entries of the main module (or of `module` when given, an HMODULE) and activates the mapping.
// Calling it again replaces the configuration. false with an error text when no entry could be patched.
bool install(const Config& config, std::string& error, void* module = nullptr);

// Puts the original entries back. The handles of listings that are still open stay valid.
void uninstall();
bool installed();

// Pure mapping, no hooks needed: the file or folder of a mod folder that stands in for `path` (a path below rom), or an empty path.
// With files_only the result is a regular file or nothing.
fs::path resolve(const fs::path& path, bool files_only = true);

struct Stats {
    std::size_t opens = 0;        // CreateFile calls
    std::size_t redirected = 0;   // ... of them answered from a mod folder
    std::size_t attributes = 0;   // GetFileAttributesExW answered from a mod folder
    std::size_t listings = 0;     // folder listings merged
};
Stats stats();

}  // namespace sw::vfs
