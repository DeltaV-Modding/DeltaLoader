// mesh.hpp - the mesh files of the game (.mesh): read, change, write.
//
// What is proven (REPORT 3.99; checked on all 3653 .mesh files of rom/):
//
//   +0   "mesh"
//   +4   u16 version   (7 in every file)
//   +6   u16 1         (1 in every file)
//   +8   u16 vertex count
//   +10  u16 0x13      (the same in every file; a layout word, not decoded)
//   +12  u16 0
//   +14  vertices, 28 bytes each: float x, y, z; u8 r, g, b, a; float nx, ny, nz
//   then u32 index count, u16 indices (triangles, every index < vertex count)
//   then u32 submesh count, then the submeshes, 52 bytes plus the name each:
//        u16 0 | u32 index count | u16 a | u16 b | float min[3] | float max[3] |
//        u16 0 | u16 name length | name | float 1, 1, 1 | u16 c
//   The submeshes use the index array one after the other: the sum of their
//   index counts is the index count of the mesh (true in all 3653 files). The
//   names are "ID<number>" in the files of the game. The meaning of a, b and c is
//   not known (b is 1 for a small first submesh of some islands, c is non-zero in
//   252 of 3905 records); they are kept and written back as they are.
//
// A mesh from nothing: add_submesh() makes a record for the whole index array.
//
//   #include "sw/render/mesh.hpp"
//
//   sw::gfx::Mesh m;
//   std::string error;
//   sw::gfx::read_mesh("box.mesh", m, error);
//   for (auto& v : m.vertices) v.y *= 2.0f;          // twice as high
//   sw::gfx::write_mesh("tall_box.mesh", m, error);  // a NEW file
//
// No game is needed. write_mesh refuses the path that was read from.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace sw::gfx {

inline constexpr std::size_t kMeshHeaderSize = 14;
inline constexpr std::size_t kMeshVertexSize = 28;
inline constexpr std::uint16_t kMeshVersion = 7;
inline constexpr std::uint16_t kMeshLayoutWord = 0x13;

struct Vertex {
    float x = 0, y = 0, z = 0;
    std::uint8_t r = 255, g = 255, b = 255, a = 255;
    float nx = 0, ny = 1, nz = 0;
};

struct Submesh {
    std::uint32_t index_count = 0;
    std::uint16_t a = 0;   // meaning not known
    std::uint16_t b = 0;   // meaning not known
    float min[3] = {0, 0, 0};
    float max[3] = {0, 0, 0};
    std::string name;
    std::uint16_t c = 0;   // meaning not known
};

struct Mesh {
    std::uint16_t version = kMeshVersion;
    std::uint16_t second_word = 1;
    std::uint16_t layout_word = kMeshLayoutWord;
    std::uint16_t reserved = 0;
    std::vector<Vertex> vertices;
    std::vector<std::uint16_t> indices;
    std::vector<Submesh> submeshes;
    std::string source;
};

// Puts one submesh over the whole index array, with the bounding box of the
// vertices and the name "ID1". Use it for a mesh that was built by hand.
void add_submesh(Mesh& mesh);

// Reads a mesh file. Checks the magic, the sizes and that every index is below
// the vertex count.
bool read_mesh(const std::string& path, Mesh& out, std::string& error);

// Writes a NEW mesh file; refuses the file the mesh was read from.
bool write_mesh(const std::string& path, const Mesh& mesh, std::string& error);

// The bounding box of the vertices. False for an empty mesh.
bool bounds(const Mesh& mesh, float min[3], float max[3]);

// Moves every vertex.
void translate(Mesh& mesh, float dx, float dy, float dz);

// Scales every vertex around the origin (the normals stay unit length for a
// uniform scale; the caller fixes them for another one).
void scale(Mesh& mesh, float sx, float sy, float sz);

}  // namespace sw::gfx
