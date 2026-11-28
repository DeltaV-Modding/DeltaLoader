// flags.hpp - the flag designs of the game and new flags without replacing any.
//
// How the game does flags (REPORT 3.96):
//
//   * A design is a CELL of the flag atlas graphics/flags.txtr (1024 x 1024,
//     cells of 64 x 32 pixels, 16 columns, 32 rows). The game keeps 162 designs
//     in a table (kRvaDesignTable) of { category, loc id, cell x, cell y, cell z }.
//   * The flag component (c_scene_vehicle_component_flag) keeps the cell it shows
//     at +0x258 (x), +0x25c (y), +0x260 (z); its constructor copies the cell of
//     the first design there.
//   * The top half of the atlas (rows 0..15) is empty: 256 free cells.
//
// So a new flag is a picture in a free cell, and showing it is a cell in the
// component. This header does both and does not replace anything:
//
//   #include "sw/render/flags.hpp"
//
//   sw::flags::watch();                              // once, in sw_mod_start
//
//   sw::gfx::Image pic = ...;                        // 64 x 32 RGBA of your own
//   std::string error;
//   sw::flags::add_flag("my flag", pic, error);      // writes graphics/flags_custom.txtr
//   sw::flags::redirect_atlas(error);                  // loads graphics/flags_custom.txtr
//   sw::flags::redirect_atlas("graphics/my_flags.txtr", error); // mod-specific atlas
//
//   for (const auto& obj : sw::flags::components())  // the flags in the world
//       sw::flags::set_cell(obj, 0, 0);              // show the first custom cell
//
// Limits that stay (REPORT 3.96):
//   * The atlas is loaded once, when the game builds its graphics. redirect_atlas
//     only works if it is installed before that moment (the injector starts the
//     mod with the game); for a game that is already running the new file is not
//     loaded until the next start.
//   * The menu of the flag component shows the 162 designs of the table; the
//     table has no room for more (the loop of the menu runs over exactly 162
//     entries), so a custom flag is not in the menu. set_cell chooses it for a
//     component directly.
//   * The way a vehicle file stores the chosen design is not mapped, so a custom
//     flag is not saved with the vehicle.
//
// x64 only. Under 32 bit every function returns false / empty.
#pragma once

#include "sw/core/obj.hpp"
#include "sw/render/textures.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace sw::flags {

// ---------------------------------------------------------------- facts
inline constexpr std::uint32_t kRvaDesignTable = 0xcc4970;   // in .data
inline constexpr int kDesignCount = 162;
inline constexpr std::size_t kDesignStride = 20;             // category, loc id, x, y, z (int each)
inline constexpr std::uint32_t kRvaDesignTableFill = 0x8ad30;  // writes the cells at the start
inline constexpr std::uint32_t kRvaMenuBuild = 0x45f1b0;     // builds the menu of the designs
inline constexpr std::uint32_t kRvaMenuCategory = 0x45f4b0;  // the category was changed
inline constexpr std::uint32_t kRvaComponentCtor = 0x45e3f0;
inline constexpr std::uint32_t kRvaLocTextGet = 0x20e550;    // (mm_string* out, int id): the text of a localisation id
inline constexpr std::uint32_t kCustomLocBase = 0x7e000000;  // ids from here are answered with the names of custom flags
inline constexpr std::size_t kMenuCapacity = 512;            // entries of the table made by show_in_menu
inline constexpr std::uint32_t kMenuBuildSize = 755;         // 0x45f1b0
inline constexpr std::uint32_t kMenuCategorySize = 553;      // 0x45f4b0
inline constexpr std::size_t kOffComponentCellX = 0x258;
inline constexpr std::size_t kOffComponentCellY = 0x25c;
inline constexpr std::size_t kOffComponentCellZ = 0x260;

// The categories of the table, in the order of the menu tabs.
inline constexpr const char* kCategoryName[5] = {"colors", "nations", "pride", "community", "shipping"};

// The cell of the atlas.
inline constexpr int kCellWidth = 64;
inline constexpr int kCellHeight = 32;
inline constexpr int kAtlasColumns = 16;
inline constexpr int kFirstUsedRow = 16;   // rows 0..15 are empty

// The default file this header writes and the game is told to load. It is a NEW
// file in rom/graphics; flags.txtr itself is never touched.
inline constexpr const char* kCustomAtlasPath = "graphics/flags_custom.txtr";

// ---------------------------------------------------------------- types
struct Design {
    int index = 0;
    int category = 0;
    std::uint32_t loc_id = 0;   // the name in the localisation table
    int cell_x = 0;
    int cell_y = 0;
    int cell_z = 0;
};

struct CustomFlag {
    std::string name;
    int cell_x = 0;
    int cell_y = 0;
};

// ---------------------------------------------------------------- functions

// The designs of the game, read from the running game (empty if it is not
// attached). The names are in mapping/<version>/flags.tsv.
std::vector<Design> designs();

// Hooks the constructor of the flag component so that the flags of the world are
// known. False if the game does not match or the hook fails.
bool watch();

// The flag components that exist (checked: the object still has the vtable of
// the component).
std::vector<Obj> components();

// The cell a component shows.
bool get_cell(const Obj& component, int& cell_x, int& cell_y);

// Makes a component show another cell (also a free cell of the atlas).
bool set_cell(const Obj& component, int cell_x, int cell_y);

// Puts a picture of exactly 64 x 32 pixels into the next free cell of the top
// half of the atlas and writes graphics/flags_custom.txtr (the original atlas
// plus every custom flag added so far). Refuses a picture of another size and
// the case that no cell is free.
bool add_flag(const std::string& name, const gfx::Image& picture, std::string& error);

bool use_flag(const std::string& name, int cell_x, int cell_y, std::string& error);

// The flags added so far, with their cells.
std::vector<CustomFlag> custom_flags();

// Tells the game to load graphics/flags_custom.txtr instead of graphics/flags.txtr.
// Needs at least one registered flag. See the limits above.
bool redirect_atlas(std::string& error);

// Same redirection, with an atlas path relative to rom/ (for example,
// "graphics/flags_betterspace.txtr"). The file must be supplied by the mod's
// Graphics folder so the overlay places it in rom/graphics before game startup.
// Different requested atlas paths cannot be combined: the later request fails
// with an error instead of silently replacing the earlier mod's atlas.
bool redirect_atlas(const std::string& rom_relative_path, std::string& error);

// ---- custom flags in the menu of the designs (REPORT 3.104) ---------------------------
// The menu builds its list from a table of exactly 162 entries and reads the name of
// each from the localisation table. This puts the custom flags (add_flag) into the menu
// WITHOUT replacing any entry: a bigger copy of the table (the 162 of the game, then the
// custom ones in the category you choose) is made in memory, the two loops that read the
// table are pointed at it, and the localisation function answers the names of the custom
// entries from the names you gave. The menu has to be built after this call (open it
// again). A flag chosen there is stored in the component like any other (the cell).
// category: 0 colors, 1 nations, 2 pride, 3 community, 4 shipping.
bool show_in_menu(int category, std::string& error);

// The number of entries the menu reads now (162 until show_in_menu).
int menu_entry_count();

// Removes the custom flags from the list and deletes the file this header made.
void clear();

}  // namespace sw::flags
