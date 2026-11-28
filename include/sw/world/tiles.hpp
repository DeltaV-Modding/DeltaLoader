// tiles.hpp - the tile system of the game by name: definitions, cells and
// placing a tile.
//
// How the game builds its world (REPORT 3.83):
//
//   1. tiles_load_definitions  reads every rom/data/tiles/*.xml into a
//                              definition (one object per file).
//   2. tiles_place_fixed       places the tiles of the game on grid cells -
//      tiles_place_random      the cells are fixed in the code; the random
//                              variant draws a position around a centre.
//   3. tiles_set_cell          makes the cell (tiles_create_cell) and copies
//                              the flags of the definition into it
//                              (tile_cell_init_from_definition).
//   4. tiles_stream_update     loads the content of the cells that are near.
//   5. waves_rebuild_grid      puts the islands into the wave grid.
//
// The objects of a tile (REPORT 3.85 to 3.87). The XML of a tile file has 24
// groups; the parser of each group makes the objects of one class and puts
// them into a list of the definition (sections()). When the tile is loaded
// the game calls the same virtual method of every object (slot 37) with the
// position of the tile:
//
//   * the position is stored only if all three coordinates are finite (not
//     NaN, not infinite); a bad position leaves the object where it was,
//   * objects with a physics body compare the matrix of the body with the
//     matrix of the object and, if they differ, queue a move command for the
//     physics thread (the body is NOT moved at once),
//   * edit grid, interactable and zone compute their box,
//   * the other classes do nothing more.
//
// This header gives the parts a mod can use by name:
//
//   #include "sw/world/tiles.hpp"
//
//   sw::tiles::watch();                              // once, in sw_mod_start
//   ...
//   auto def = sw::tiles::definition("island12.xml");
//   if (def.found) sw::mod::log("is_island=%d", def.is_island);
//
//   sw::tiles::Cell cell;
//   if (sw::tiles::cell_at(-20, -10, cell)) sw::mod::log("%s", cell.name.c_str());
//
//   sw::tiles::place("my_island.xml", 40, 40, error);   // queued
//
// place() is queued because the game can only place while it builds its
// world: the cell is made directly after the game has placed its own tiles
// (the same moment mods/islands uses). The file has to be in
// rom/data/tiles/ before the world is built.
//
// x64 only. Everything is false / empty under 32 bit and without a world.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace sw::tiles {

// A group of the tile XML. The game reads 23 groups out of every tile file;
// each group becomes a list in the definition.
struct Section {
    std::string_view group;    // the XML element that holds the list ("meshes")
    std::string_view element;  // the XML element of one entry ("mesh"), may be the same
    unsigned object_size;      // bytes the parser allocates per entry
    unsigned definition_offset;  // the ring list of this group inside the definition
    std::string_view cls;      // the class of the objects (proven by the RTTI)
    std::string_view placement;  // what the object does when the game puts it into the world (see above)
};

// The groups of the tile XML, in the order the game parses them.
const std::vector<Section>& sections();

// The attributes of the root element <definition> that the game reads.
struct Attribute {
    std::string_view xml;
    std::string_view type;     // bool, int, float
    unsigned definition_offset;
    unsigned cell_offset;      // where the cell keeps its copy (0 = none)
};
const std::vector<Attribute>& attributes();

// What the game keeps for a loaded definition.
struct Definition {
    bool found = false;
    bool is_island = false;
    bool is_volcanic = false;
    float sea_floor_height = 0.0f;
    int tile_type = 0;         // the attribute tile_type
    bool purchasable = false;
    int purchase_cost = 0;
};

// A cell of the level.
struct Cell {
    int gx = 0;
    int gy = 0;
    std::string name;          // the file the cell was made from
    bool is_island = false;
    bool is_volcanic = false;
    float sea_floor_height = 0.0f;
    int tile_type = 0;
    bool purchasable = false;
    int purchase_cost = 0;
    int state = 0;             // where the streaming has brought the cell (state_name)
    int requested = 0;         // where the streaming wants it to go
};

// What a state value of a cell means. Derived from the transitions of the
// streaming (REPORT 3.85); "unknown" for a value that was never seen.
const char* state_name(int state);

// The moments of the tile system that a mod can react to.
enum class Event {
    definitions_loaded,   // the game has read all tile files (once per start)
    world_created,        // the game builds a world and places its tiles
    tiles_placed,         // directly after the game placed its tiles (place() runs here)
    cell_created,         // a cell was made; EventInfo has its grid position
    stream_update,        // every frame: the streaming looks at the cells
    tiles_placed_late,    // after tiles_placed AND after the tiles that mods queued in it were placed (cells() has them): decide here whether a tile is missing
};

struct EventInfo {
    Event event;
    int gx = 0;           // only for cell_created
    int gy = 0;
};

using EventCallback = void (*)(const EventInfo& info, void* user);

// Runs the callback at the moment. The callback is on the thread of the game:
// keep it short. Needs no watch().
bool on(Event event, EventCallback callback, void* user, std::string& error);
bool off(Event event, EventCallback callback, void* user);

// The cells of the level that exist (scans the grid of the level).
std::vector<Cell> cells();

// The cells inside a rectangle of grid cells (both corners included).
std::vector<Cell> cells_in(int min_gx, int min_gy, int max_gx, int max_gy);

// The cell and its eight neighbours are free: the test the game makes for a RANDOM island (tiles_place_random 0x577bc0,
// tiles_query_cells 0x8b9790). place() does NOT use it - see is_empty_in().
bool is_free(int gx, int gy);

// No cell exists at this grid cell, nothing else. A tile may touch its neighbours: the game's own fixed placement
// (tiles_place_fixed 0x57da40) lays a whole grid of adjacent tiles, one cell after the other. This is the test place()
// and place_in_level() make (REPORT 3.83, 3.154i). Needs a world.
bool is_empty_in(int level, int gx, int gy);

// The grid cells a tile can be placed on in the level (place() refuses the others with "outside the level"): the level is 256 x 256 cells
// around its origin, and a tile needs its eight neighbours inside too. False before a world exists.
bool placeable_bounds(int& min_gx, int& min_gy, int& max_gx, int& max_gy);

// The levels of the world. Level 0 is the Earth (everything else in this header uses it), level 1 the Moon of the Space DLC: the world
// update picks level (first + (x > 156 km)) % count for a position (REPORT 3.154g). The number of levels, and the bounds of one of them.
int level_count();
bool placeable_bounds_in(int level, int& min_gx, int& min_gy, int& max_gx, int& max_gy);

// The cells of one level inside a rectangle (both corners included).
std::vector<Cell> cells_in_level(int level, int min_gx, int min_gy, int max_gx, int max_gy);

// The size (cells) and the origin (cell) of a level. tiles_find_cell (0x578f80) finds a cell only inside origin +- size / 2, so a tile outside
// that is never found even when it was placed; the quadtree itself reaches +-128 cells around the origin. Level 0 is 256 x 256.
bool level_size(int level, int& size_x, int& size_y, int& origin_x, int& origin_y);
// Changes the size of a level (2..256 cells, even). Call it in the event tiles_placed, before tiles are placed into the level.
// Not tested in the game: other code of the game may expect the size it made.
bool set_level_size(int level, int size_x, int size_y);

// place() into another level (1 = the Moon). The same rules and the same report.
// dense = true: only the cell itself has to be free, not its eight neighbours (the rule of place(), made for single islands). A grid of tiles that
// touch each other (a planet of 32 x 32 tiles) needs dense, otherwise every second tile is refused as "taken" by its neighbour (seen in the log of Mars).
bool place_in_level(int level, std::string_view file, int gx, int gy, std::string& error, bool dense = false);

// No cell in the rectangle of grid cells (both corners included) of the level: the question the quadtree answers itself (the Area query of the
// placement), not a scan of cells.
bool area_empty(int level, int min_gx, int min_gy, int max_gx, int max_gy);

// Starts watching for the world and for the moment in which tiles can be
// placed. False if the game functions do not match or a hook fails.
bool watch();

// A world has been seen.
bool ready();

// The definition of a tile file ("island12.xml" or "data/tiles/island12.xml").
Definition definition(std::string_view file);

// The cell at a grid cell, if there is one.
bool cell_at(int gx, int gy, Cell& out);

// Queues a tile for placing when the game builds its next world. Refuses a
// grid cell outside the level, a tile file the game does not know, and a
// cell that is already taken. A cell whose neighbour is taken is allowed
// (the game's fixed placement builds contiguous grids; the neighbour rule is
// only the game's rule for a random island). The refusal is reported at the
// moment of placing (last_report()). Returns false only if watch() was not
// called.
bool place(std::string_view file, int gx, int gy, std::string& error);

// What happened at the last moment of placing: one line per tile.
std::vector<std::string> last_report();

// A tile that lands at a RANDOM place, the same place for the same world seed.
// The tile is put around (center_gx, center_gy), at least min_distance and at
// most max_distance grid cells away (in each axis, like the game's own random
// islands, REPORT 3.83), on the first free cell that the draws find (1000 tries,
// the game's limit). The draws come from the seed of the world (the number of
// the new game: world_seed()) mixed with the file name, so every tile has its
// own stable place for a seed, and another seed gives another place. Needs
// watch(); like place(), it is made when the game builds its next world.
bool place_random(std::string_view file, int center_gx, int center_gy, int min_distance,
                  int max_distance, std::string& error);

// The seed of the world that is being built (the number the player typed at
// the new game, or the one of the save). Valid after the game has placed its
// tiles (in the event tiles_placed); 0 before that.
int world_seed();

// The number of tiles that wait for the next world.
std::size_t pending();

// Forgets the queue (the skeleton calls this on unload).
void clear();

}  // namespace sw::tiles
