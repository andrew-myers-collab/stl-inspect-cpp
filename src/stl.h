// stl-inspect: read STL meshes and check them for 3D print defects.
#pragma once

#include <array>
#include <cstddef>
#include <string>
#include <vector>

namespace stli {

using Vec3 = std::array<double, 3>;

struct Triangle {
    Vec3 normal{};                // normal as stored in the file (can be zero)
    std::array<Vec3, 3> v{};      // vertices in file order
};

struct Mesh {
    std::vector<Triangle> tris;
    std::string format = "memory";  // "binary", "ascii" or "memory"
};

// Parse STL bytes. Binary is detected by the size check, ASCII by the "solid" keyword.
bool parse_stl(const std::string& data, Mesh& mesh, std::string& err);
bool read_stl(const std::string& path, Mesh& mesh, std::string& err);

std::string to_binary_stl(const Mesh& mesh);
std::string to_ascii_stl(const Mesh& mesh, const std::string& name);
bool write_stl(const std::string& path, const Mesh& mesh, bool ascii, std::string& err);

struct Report {
    std::size_t triangles = 0;
    std::size_t unique_vertices = 0;
    std::size_t edges = 0;
    Vec3 bbox_min{};
    Vec3 bbox_max{};
    double surface_area = 0.0;
    double signed_volume = 0.0;
    std::size_t degenerate = 0;
    std::size_t duplicate = 0;
    std::size_t open_edges = 0;
    std::size_t nonmanifold_edges = 0;
    std::size_t orientation_conflicts = 0;  // shared edges that both faces walk in the same direction
    std::size_t inverted_faces = 0;
    bool inside_out = false;
    std::size_t normal_mismatch = 0;        // stored normal points against the winding normal
    bool watertight = false;

    std::vector<std::string> defects() const;
    bool pass() const { return defects().empty(); }
};

// weld_tol: vertices closer than this (per axis grid) count as the same vertex.
Report analyze(const Mesh& mesh, double weld_tol = 1e-6);

std::string format_text(const Report& r, const std::string& name, const std::string& format);
std::string format_json(const Report& r, const std::string& name, const std::string& format);
std::string json_escape(const std::string& s);

// Unit normal from the vertex winding (zero for a degenerate triangle).
Vec3 winding_normal(const Triangle& t);
Triangle make_triangle(const Vec3& a, const Vec3& b, const Vec3& c);

// Synthetic test meshes. All are axis-aligned cubes from 0 to size.
Mesh make_cube(double size);
Mesh make_cube_with_hole(double size);   // top face removed
Mesh make_flipped_face(double size);     // top face wound the wrong way
bool make_named(const std::string& kind, double size, Mesh& mesh);

}  // namespace stli
