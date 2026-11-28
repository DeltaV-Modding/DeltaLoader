// textures.hpp - the texture files of the game (.txtr) and the flag atlas.
//
// What is proven (REPORT 3.94): a TXTR file of version 3 and format 2 is a
// header of 23 bytes followed by RGBA pixels (8 bit per channel, row by row from
// the top), then two more bytes. flags.txtr is such a file, 1024 x 1024, and its
// top half is empty (white with alpha 0), so a new flag can be put there without
// replacing one that exists.
//
//   #include "sw/render/textures.hpp"
//
//   sw::gfx::Texture atlas;
//   std::string error;
//   sw::gfx::read(game_folder + "/rom/graphics/flags.txtr", atlas, error);
//
//   sw::gfx::Image flag = ...;                      // 64 x 32 RGBA of your own
//   int x = 0, y = 0;
//   if (sw::gfx::find_free(atlas, flag.width, flag.height, x, y))
//       sw::gfx::put(atlas, flag, x, y, error);     // refuses a used place
//   sw::gfx::write("my_flags.txtr", atlas, error);  // a NEW file
//
// What is NOT offered, because it is not mapped: making the game choose or load
// the new picture. How a flag design is selected (the index of the property of
// the flag component and the texture coordinates) is open, and the game reads
// rom/graphics/flags.txtr from its own path. Texture files of format 3 are not
// read (they are packed; the format is not decoded).
//
// No game is needed: this is file work. Nothing in rom/ is ever written by this
// header - write() takes the path of the output and refuses to write over the
// file it read from.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace sw::gfx {

// ---------------------------------------------------------------- facts
// Where the game keeps them (stormworks64.exe 1.15.25).

inline constexpr const char* kFlagAtlasPath = "graphics/flags.txtr";       // below rom/
inline constexpr const char* kFlagShaderVertex = "graphics/shaders/flags.glslv";
inline constexpr const char* kFlagShaderFragment = "graphics/shaders/flags.glslf";
inline constexpr const char* kFlagDefinitions[3] = {
    "data/definitions/flag_small.xml", "data/definitions/flag_medium.xml",
    "data/definitions/flag_large.xml"};
inline constexpr const char* kFlagPoleMeshes[3] = {
    "meshes/component_flagpole_small.mesh", "meshes/component_flagpole_medium.mesh",
    "meshes/component_flagpole_large.mesh"};
inline constexpr int kFlagComponentType = 65;   // type="65" in the three definitions

// The atlas: 1024 x 1024, the top half is empty, the flags are in blocks below.
inline constexpr int kFlagAtlasSize = 1024;
inline constexpr int kFlagAtlasEmptyRows = 512;   // y 0..511 is free
inline constexpr int kFlagCellWidth = 64;         // a flag of the main block
inline constexpr int kFlagCellHeight = 32;

// The loader of the game: 0x20fa80(texture_manager, mm_string* path, texture** out,
// ..., 2, 0), called for graphics/flags.txtr in 0x6b20c0 at 0x6b2251; the result
// is stored in the asset structure at +0x50.
inline constexpr std::uint32_t kRvaTextureLoad = 0x20fa80;
inline constexpr std::uint32_t kRvaGraphicsAssetsInit = 0x6b20c0;
inline constexpr std::size_t kOffFlagTexture = 0x50;

// The classes around the flag (RTTI, vtables in stormworks64.exe 1.15.25). The
// component is a small simulated object of 0x2c8 bytes (a flag in the wind, with
// a random phase at +0x274); its vtable has only the slots 0..7 of its own. The
// property classes with "flag" in the name are bit-flag properties of 64 / 128
// bits (a bit is toggled by 0x29f470) and are NOT the choice of the flag design.
inline constexpr std::uint32_t kVtableFlagComponent = 0xafeae8;      // c_scene_vehicle_component_flag
inline constexpr std::size_t kFlagComponentSize = 0x2c8;
inline constexpr std::uint32_t kVtableMaterialFlag = 0xb0a5c0;       // c_material_flag
inline constexpr std::uint32_t kVtableMaterialFlagClip = 0xb4f148;   // c_material_flag_clip
inline constexpr std::uint32_t kVtablePropertyFlag = 0xb73410;       // c_properties_element_flag
inline constexpr std::uint32_t kVtablePropertyFlag64 = 0xafcbe0;     // c_properties_element_flag_64
inline constexpr std::uint32_t kVtableUiPropertyFlag = 0xb79bf8;     // c_ui_properties_element_flag
inline constexpr std::uint32_t kVtableUiPropertyFlag128 = 0xb7bea8;  // c_ui_properties_element_flag_128

// The file format.
inline constexpr std::size_t kTxtrHeaderSize = 23;
inline constexpr std::size_t kTxtrTrailerSize = 2;
inline constexpr std::uint32_t kTxtrVersion = 3;
inline constexpr std::uint32_t kTxtrFormatRgba = 2;

// ---------------------------------------------------------------- types

// A picture without a file format: RGBA, row by row from the top.
struct Image {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgba;   // width * height * 4
};

// A texture file that was read. The header and the trailer are kept as they are,
// so write() produces a file the game can read.
struct Texture {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgba;
    std::array<std::uint8_t, kTxtrHeaderSize> header{};
    std::array<std::uint8_t, kTxtrTrailerSize> trailer{};
    std::string source;   // the path it was read from
};

// ---------------------------------------------------------------- functions

// Reads a TXTR file of version 3, format 2 (RGBA, square).
bool read(const std::string& path, Texture& out, std::string& error);

// Writes a NEW file. Refuses the path the texture was read from.
bool write(const std::string& path, const Texture& texture, std::string& error);

// Is the rectangle empty (every pixel has alpha 0)?
bool is_empty(const Texture& texture, int x, int y, int width, int height);

// The first empty place of that size, searched row by row in steps of the
// size. False if there is none.
bool find_free(const Texture& texture, int width, int height, int& x, int& y);

// The empty places of that size (the grid of cells width x height).
std::vector<std::pair<int, int>> free_cells(const Texture& texture, int width, int height);

// Puts a picture into the texture. Refuses (false and an error) if it does not
// fit or if one pixel of the place is not empty: nothing that is there is
// replaced. Fully transparent pixels of the picture are written with alpha 1,
// because alpha 0 means "empty".
bool put(Texture& texture, const Image& image, int x, int y, std::string& error);

// Cuts a rectangle out of a texture (for example one flag).
bool crop(const Texture& texture, int x, int y, int width, int height, Image& out);

// ---------------------------------------------------------------- every format
// The header as the reader of the game walks it (0x1935c0 and 0x193640, REPORT 3.99):
//   "TXTR", u32 version 3, u32 format, u8 flag, u16 width, u16 height,
//   u8 mip count, u8 0, then per mip level: u32 size, the data; then two bytes.
// Format 2 is RGBA 8 bit (4 bytes per pixel); format 3 is BC3 / DXT5 (16 bytes per
// 4 x 4 block, at least one block per level). Formats 1, 4 and 5 are accepted by
// the reader of the game but no file of rom/ uses them; they are read as raw levels.
struct TextureFile {
    std::uint32_t format = 0;
    bool flag = false;
    int width = 0;
    int height = 0;
    std::vector<std::vector<std::uint8_t>> levels;   // as stored
    std::array<std::uint8_t, 2> trailer{};
    std::string source;
};

inline constexpr std::uint32_t kTxtrFormatBc3 = 3;

// Reads any TXTR file of version 3 (all levels). Checks that the levels use the
// whole file.
bool read_file(const std::string& path, TextureFile& out, std::string& error);

// Writes a NEW file; refuses the file that was read.
bool write_file(const std::string& path, const TextureFile& file, std::string& error);

// Decodes one level (0 = the largest) to RGBA. Format 2 is copied, format 3 is
// decoded as BC3. Other formats are refused.
bool decode(const TextureFile& file, int level, Image& out, std::string& error);

// BC3 / DXT5 to RGBA (width and height in pixels).
bool decode_bc3(const std::vector<std::uint8_t>& data, int width, int height, Image& out);

// RGBA to BC3 / DXT5: per 4 x 4 block the two colour endpoints are the corners of
// the bounding box of its colours (quantised to 565) and the two alpha endpoints are
// its largest and smallest alpha; every pixel gets the nearest of the four colours
// and the nearest of the eight alphas. Simple and fast; the error of a smooth
// picture is a few steps of 255 (tested against the files of the game).
bool encode_bc3(const Image& image, std::vector<std::uint8_t>& out);

// Makes a texture file from a picture, as the game's reader wants it: the picture
// has to be square and a power of two (4 to 4096). Format 2 has one level;
// format 3 (BC3) has the whole chain of levels down to 1 x 1, each made by
// averaging 2 x 2 pixels of the level above. The trailer is 0, 0.
bool make_texture(const Image& image, std::uint32_t format, TextureFile& out, std::string& error);

}  // namespace sw::gfx
