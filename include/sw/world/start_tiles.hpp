// start_tiles.hpp - the start bases of a new game, with your own tile, title
// and description.
//
// The "New game" menu has two things that are easy to mix up:
//
//   1. the GAME MODE (Classic, Custom, ...): three entries with a description
//      and a pair of tile paths each - define() / options() below, and
//   2. the page CHOOSE BASE: a grid of cards, each with a title, a picture of
//      the tile and a description ("Starter base", "Helicopter base", ...).
//      This is where a player chooses the start tile of a savegame. Add your
//      own card with add_base().
//
//   #include "sw/world/start_tiles.hpp"
//
//   sw::start_tiles::watch();                       // once, in sw_mod_start
//
//   sw::start_tiles::Base mine;
//   mine.key         = "my_island";                  // rom/data/tiles/my_island.xml
//   mine.title       = "My island";
//   mine.description = "A small island with a lighthouse.";
//   std::string error;
//   sw::start_tiles::add_base(mine, error);
//
// The key names the tile file WITHOUT folder and extension. The game draws
// the picture of the card from the file <key>_map_geometry.bin next to the
// tile; the name is always the key plus "_map_geometry.bin", for every tile of
// the game and for yours. The tile file <key>.xml has to be in
// <game folder>\rom\data\tiles\. If the .bin is missing, add_base makes it
// for you by copying the .bin of another tile (geometry_template, by default
// "moon_surface_0_0"): the card then shows that tile's picture until you put
// your own .bin there. add_base only refuses when neither exists.
//
// The spawn (REPORT 3.91). The game does not place the tile of a card by
// itself: its own bases lie at fixed cells in the code. At the start of a game
// it looks for the cell whose name is the tile of the chosen card and spawns
// the player at the marker with marker_type="5" of that cell; if there is no
// such cell it uses the position 0, 8, 0. So the mod puts the tile of the
// chosen card into the world, directly after the game has placed its own
// tiles, if no cell of that name exists yet (a tile that a map placed already
// is left alone). The tile therefore needs a marker with marker_type="5".
//
// The rest of this comment is about the game MODE entries (define()).
//
//   sw::start_tiles::Custom mine;
//   mine.title       = "My mode";
//   mine.description = "...";
//   sw::start_tiles::define(0, mine);               // replaces the first mode
//
// What is known (REPORT 3.88) and what is not:
//
//   * The three starts, their description strings in the menu, and the two
//     tile paths of each start are located. They are listed below as
//     constants, so a mod can read them without a number of its own.
//   * The description is a string of the menu that the game shows as it is.
//     The game has NO separate title slot that is proven: a title is written
//     in front of the description ("Title - description").
//   * The tile paths are strings that the game keeps and copies when it
//     starts a game. That the game then really starts ON the new tile has
//     not been tried: the placement of the tiles is fixed in the code of the
//     game (REPORT 3.16), so a start tile that the placement does not know
//     is only found if the file exists in rom/data/tiles/.
//   * Adding a FOURTH entry to the menu is not offered: the list of the
//     locations that the menu shows is filled by code that is not mapped
//     yet. define() replaces one of the three starts; clear() puts it back.
//
// Everything the mod changes in the three modes is put back when the mod is
// unloaded. A base card that was added stays in the menu until the menu is
// built again (the game owns it from then on).
//
// x64 only. Under 32 bit every function returns false / empty.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace sw::start_tiles {

// ---------------------------------------------------------------- variables
// Where the game keeps the parts of a start (stormworks64.exe 1.15.25).

inline constexpr int kOptionCount = 3;

// The menu: c_ui_main_menu_new_game_view (RTTI class name) with this
// vtable. The menu object keeps the description of each start as an
// mm_string at these offsets (the game shows the string at this place).
inline constexpr std::uint32_t kRvaMenuVtable = 0xb792a0;
inline constexpr std::uint32_t kRvaMenuTick = 0x6ecac0;       // slot 3, every frame
inline constexpr std::size_t kOffMenuDescription[kOptionCount] = {0x160, 0x150, 0x140};
inline constexpr std::size_t kOffMenuSelector = 0xa8;          // the selector of the start
inline constexpr std::size_t kOffMenuMultiplayerFlag = 0x139;  // byte: use the multiplayer base

// The localisation texts that the menu starts with (the description of each
// start, in the order of the options).
inline constexpr std::uint32_t kLocDescription[kOptionCount] = {0x1c8, 0x1c9, 0x1ca};
inline constexpr std::uint32_t kLocLocationTitle = 0x388;      // title of the location pane

// The tile paths: a structure of the game per start, 0x10 bytes in front of
// the first path. Each path is an mm_string.
//   +0x10  the tile the game starts on
//   +0x20  the tile the game starts on in the arid variant
inline constexpr std::uint32_t kRvaStartStruct[kOptionCount] = {0xcefdd0, 0xcf5f60, 0xcf41c0};
inline constexpr std::uint32_t kRvaStartStructMultiplayer = 0xcefe40;  // replaces the third
inline constexpr std::size_t kOffTile = 0x10;
inline constexpr std::size_t kOffAridTile = 0x20;

// What the game ships with (the paths it starts with).
inline constexpr const char* kDefaultTile[kOptionCount] = {
    "data/tiles/island12.xml", "data/tiles/island12.xml", "data/tiles/island15.xml"};
inline constexpr const char* kDefaultAridTile[kOptionCount] = {
    "data/tiles/arid_island_5_14.xml", "data/tiles/arid_island_5_14.xml",
    "data/tiles/arid_island_26_14.xml"};
inline constexpr const char* kMultiplayerTile = "data/tiles/island_43_multiplayer_base.xml";

// ---------------------------------------------------------------- bases
// The page "Choose base" (REPORT 3.89). main_menu_state::build_ui makes one
// location descriptor per card by calling 0x847fb0 and puts it into a ring of
// the new game menu and a card into the location selector.

inline constexpr std::uint32_t kRvaBuildUi = 0x83a7b0;      // main_menu_state::build_ui
inline constexpr std::uint32_t kRvaAddBase = 0x847fb0;      // (state, ctx, title*, key*, description*)
inline constexpr std::size_t kOffStateInterface = 0xbdbb0;  // state -> the menu interface
inline constexpr std::size_t kOffInterfaceNewGame = 0x78;   // interface -> new game menu
inline constexpr std::size_t kOffInterfaceLocations = 0x80; // interface -> location selector
inline constexpr std::size_t kOffMenuLocations = 0xc0;      // new game menu: ring of descriptors
// The ring: {pointer, capacity +8, start +0xc, count +0x10}, entries are
// pointers to a descriptor of 0x40 bytes:
inline constexpr std::size_t kOffDescTile = 0x00;           // mm_string "data/tiles/<key>.xml"
inline constexpr std::size_t kOffDescGeometry = 0x10;       // mm_string "data/tiles/<key>_map_geometry.bin"
inline constexpr std::size_t kOffDescTitle = 0x20;          // mm_string, the title of the card
inline constexpr std::size_t kOffDescDescription = 0x30;    // mm_string, the text under the picture
inline constexpr std::size_t kDescSize = 0x40;

// ---------------------------------------------------------------- types

// A card of the page "Choose base".
struct Base {
    std::string key;          // the tile file without folder and extension
    std::string title;
    std::string description;
    // The key of a tile whose _map_geometry.bin is copied when yours is
    // missing (the picture of the card). Empty = "moon_surface_0_0".
    std::string geometry_template;

    // Where the tile is put into the world when the player starts a game with
    // this card (see "the spawn" below). By default the mod searches the
    // nearest free grid cell around the origin; set these to choose the cell.
    bool fixed_cell = false;
    int grid_x = 0;
    int grid_y = 0;
};

// What the menu has now.
struct BaseInfo {
    std::string tile;         // data/tiles/<key>.xml
    std::string geometry;     // data/tiles/<key>_map_geometry.bin
    std::string title;
    std::string description;
};


// One start of the new game menu as it is now.
struct Option {
    int index = 0;
    std::string description;  // empty while the menu is closed
    std::string tile;
    std::string arid_tile;
};

// Your own start.
struct Custom {
    std::string title;        // written in front of the description
    std::string description;
    std::string tile;         // empty = keep the tile of the game
    std::string arid_tile;    // empty = keep the arid tile of the game
};

// ---------------------------------------------------------------- functions

// Hooks the menu. False if the game does not match the mapping or the hook
// fails.
bool watch();

// Adds a card to the page "Choose base". It is made when the page is built
// (the game builds it when the main menu opens; open the menu again after the
// mod started). False and an error if the tile file is missing, no picture
// can be made for it, or a text is too long. Needs watch().
bool add_base(const Base& base, std::string& error);

// Forgets the cards that are waiting (a card already in the menu stays).
void remove_bases();

// The cards that the menu has now (empty while it was not built).
std::vector<BaseInfo> bases();

// What the mod did at the last start of a game: the tile of the chosen card
// and where it was put (empty if the chosen start is not one of the mod's
// cards).
std::string last_start();

// The new game menu is open (it was seen in its last frame).
bool menu_open();

// The three starts as they are now.
std::vector<Option> options();

// Replaces the start `option` (0..2) with your own. The description is
// written into the menu while it is open (and again whenever it is opened).
bool define(int option, const Custom& custom);

// The single parts.
bool set_description(int option, std::string_view text);
bool set_tile(int option, std::string_view file);
bool set_arid_tile(int option, std::string_view file);

// Puts one start back (option 0..2) or all of them (-1).
void clear(int option = -1);

}  // namespace sw::start_tiles
