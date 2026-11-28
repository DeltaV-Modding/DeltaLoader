// trees.hpp - the kind of tree per tile: fir, snow or burnt.
//
// What is proven (REPORT 3.140, 3.141; static, the decompiled foliage pass and the file of the game):
//
//   * A tree is four numbers in <tile>_instances.xml (x, y, z, scale). It has no kind. The kind is a field of the
//     DRAW ELEMENT of a 500 m chunk of trees: int at +0xf8 (0 fir, 1 burnt, 2 snow) and the level of detail at
//     +0xfc (0..2). The position is the bounding box of the element's trees in world metres: 6 doubles at +0x90
//     (minimum x, y, z, then maximum x, y, z); its centre says which 500 m chunk and which tile the element is in.
//   * The nine meshes meshes/trees/fir_tree*.mesh are loaded by one function (0x6b20c0) into nine slots of the
//     mesh library: slot = library + 0x1c0 + (kind * 3 + lod) * 8 (fir, fir lod 1, fir lod 2, burnt, ..., snow lod 2).
//   * renderer_draw_frame (0x6d4de0) computes that slot in TWO places with the same 35 bytes (the foliage pass at
//     0x6d701c and the second pass at 0x6d7848, a scan of .text finds exactly these two). The next instruction
//     (mov rcx, rax) and the one after it (the slot is stored on the stack) need the slot in rax.
//
// What this header does: it replaces those 35 bytes at both places by a jump to a stub that calls a function of
// ours with the draw element and the library. The function returns the slot of the original formula, unless a
// rule says the chunk or its tile has another kind. A burnt tree (kind 1 from the game: a forest fire) is never
// replaced by a living one; the kind "burnt" forces the dead mesh.
//
//   #include "sw/world/trees.hpp"
//
//   sw::trees::watch();                                          // once, in sw_mod_start; false if a place differs
//   sw::trees::set_tile(3, -2, sw::trees::Kind::snow);           // the tile at grid cell (3, -2)
//   sw::trees::set_chunk(7, -3, sw::trees::Kind::burnt);         // one 500 m chunk
//   sw::trees::unwatch();                                        // in sw_mod_stop: the original bytes are back
//
// A tile is 1000 m and centred on (1000 * gx, 1000 * gz); a chunk is 500 m and starts at 500 * cx, so a tile holds
// the chunks floor((cx + 1) / 2) = gx. The last rule that matches wins. Both places are patched or neither.
//
// Not shown: that the draw element is what this says in every case (the numbers of the first drawn chunks are
// kept, see chunk_seen()), and that nothing else reads the kind. Nothing was run in the game. A draw that is inside
// the 35 bytes at the moment they are written (a few nanoseconds per frame) is not protected.
//
// More kinds than three (palm, cactus, their dead versions) need more meshes: the library has exactly nine slots.
// That is the next step (REPORT 3.141).
#pragma once

#include <cstddef>
#include <cstdint>

namespace sw::trees {

enum class Kind : int {
    fir = 0,
    burnt = 1,
    snow = 2,
    // kinds of your own (set_custom_kind): meshes the mod loads itself, beside the game's three
    custom1 = 3,
    custom2 = 4,
    custom3 = 5,
    custom4 = 6,
};
inline constexpr int kCustomKinds = 4;

// ---- proven places of the game (v1.15.27) ---------------------------------------------
inline constexpr std::uint32_t kRvaDrawFrame = 0x6d4de0;      // renderer_draw_frame
inline constexpr std::uint32_t kRvaSiteFoliage = 0x6d701c;    // the first place (shader object at renderer + 0x6c0)
inline constexpr std::uint32_t kRvaSiteSecond = 0x6d7848;     // the second place (+ 0x760)
inline constexpr std::size_t kSiteBytes = 35;                 // movsxd .. add rax, 0x1c0
inline constexpr std::uint32_t kRvaMeshLibraryLoader = 0x6b20c0;
inline constexpr std::size_t kOffElementKind = 0xf8;          // int
inline constexpr std::size_t kOffElementLod = 0xfc;           // int
// The bounding box of the trees of the element, in world metres: 3 doubles (x, y, z) for the minimum and 3 for the maximum.
// Found in a player's log of the first draw elements (REPORT 3.141c): an element near the start island had a box around
// (0, 10, 35), others boxes around (4000, 20, -3000) and (-12000, 10, 11000). The ints at +0x08 / +0x0c are 0 for every element.
inline constexpr std::size_t kOffElementBoxMin = 0x90;
inline constexpr std::size_t kOffElementBoxMax = 0xa8;
inline constexpr std::uintptr_t kLibrarySlotsOffset = 0x1c0;  // the nine mesh slots, 8 bytes each

// The slot of the game's formula, relative to the library: 0x1c0 + (kind * 3 + lod) * 8. lod 0..2.
constexpr std::uintptr_t slot_offset(Kind kind, int lod) {
    return kLibrarySlotsOffset + (static_cast<std::uintptr_t>(kind) * 3 + static_cast<std::uintptr_t>(lod)) * 8;
}

// The chunk of 500 m that holds a position in metres: floor(metres / 500).
inline int chunk_of_metres(double metres) {
    const long long f = static_cast<long long>(metres / 500.0);
    return static_cast<int>(metres < 0.0 && static_cast<double>(f) * 500.0 != metres ? f - 1 : f);
}

// The tile (grid cell) that holds a chunk index; floor((c + 1) / 2), also for negative numbers.
constexpr int tile_of_chunk(int chunk) {
    const int n = chunk + 1;
    return n >= 0 ? n / 2 : -((-n + 1) / 2);
}

// ---- rules (they work without a game: the table is plain data) --------------------------
// Sets the kind of a tile / a chunk. False for a kind that is not one of the three.
bool set_tile(int gx, int gz, Kind kind);
bool set_chunk(int cx, int cz, Kind kind);
// Removes a rule / all rules.
bool clear_tile(int gx, int gz);
bool clear_chunk(int cx, int cz);
void clear_rules();
std::size_t rule_count();

// The kind a chunk is drawn with, given the kind the game asks for. This is what the stub calls.
Kind resolve(Kind original, int cx, int cz);

// ---- the patch ------------------------------------------------------------------------
// Checks the 35 bytes at both places (and the instruction after them), then patches both. False when the game
// does not match, the runtime is not attached, a stub cannot be placed within 2 GB of the image, or this is
// the 32 bit build. Calling it again after a success returns true.
bool watch();
// Puts the original bytes back. The stubs stay allocated, so a draw that is just inside one can finish.
void unwatch();
bool active();

// The draw elements are in a frame whose origin moves with the camera (the game subtracts three doubles from world positions). The
// origin in world metres is added to the box of an element before the chunk is worked out. Default 0, 0 (the frame is the world).
void set_origin(double x, double z);

// A kind of tree of your own. `base` is the name of three mesh files in the game's folder meshes/trees (they can come from a mod
// folder, see the overlay): <base>.mesh, <base>_lod_1.mesh and <base>_lod_2.mesh. The meshes are loaded by the game's own
// loader while it loads its tree meshes, so call this BEFORE the game loads a world (watch() places the hook). A tile whose
// rule says custom1..custom4 is drawn with these meshes; as long as they are not loaded the game's kind is drawn. False for a kind that is
// not custom1..custom4, a name that is empty or has characters other than letters, digits, '_' and '-', or a game that does not match.
bool set_custom_kind(Kind kind, const char* base);
// How many of the custom kinds have their three meshes loaded (for the log).
int custom_kinds_loaded();
// For the log: the first quadwords behind the slots of the custom kinds and behind the game's own fir slots (to compare what the loader made).
// Returns the number of characters written (0 when nothing is loaded).
std::size_t custom_describe(char* out, std::size_t capacity);

// ---- what was drawn ---------------------------------------------------------------------
struct ChunkSeen {
    int cx = 0, cz = 0;
    int kind = 0, lod = 0;     // as the game asked
    int drawn_kind = 0;        // as it was drawn
};
// Copies up to max of the first distinct chunks that were drawn (at most 64); returns how many.
std::size_t chunk_seen(ChunkSeen* out, std::size_t max);

// The first draw elements the stub saw (each element once, by address): the first 0x100 bytes as 32 quadwords. The ints at
// +0x08 / +0x0c turned out to be 0 for every element (a player's log), so they are NOT the chunk index; this is for finding where
// the position of the chunk is stored.
struct ElementSample {
    std::uintptr_t address = 0;
    std::int32_t kind = 0, lod = 0;
    std::uint64_t q[32] = {};
};
std::size_t element_samples(ElementSample* out, std::size_t max);   // at most 24

}  // namespace sw::trees
