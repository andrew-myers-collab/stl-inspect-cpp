// stl-inspect: read STL meshes and check them for 3D print defects.
#pragma once

#include <array>
#include <cstddef>
#include <string>
#include <vector>

namespace stli {

using Vec3 = std::array<double, 3>;

inline Vec3 sub(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
inline Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
inline double dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

struct Triangle {
    Vec3 normal{};                // normal as stored in the file (can be zero)
    std::array<Vec3, 3> v{};      // vertices in file order
};

struct Mesh {
    std::vector<Triangle> tris;
    std::string format = "memory";  // "binary", "ascii", "obj" or "memory"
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
    std::size_t shells = 0;                 // groups of kept faces joined by shared edges

    std::vector<std::string> defects() const;
    bool pass() const { return defects().empty(); }
};

// weld_tol: vertices closer than this (per axis grid) count as the same vertex.
// weld_near: after the grid snap, also merge vertices in the same or a neighbor cell (27 cells) that are at
// most weld_tol apart. A union-find joins them, so a chain of close points becomes one vertex. The merge
// is skipped when weld_grid_ok() is false. With weld_near false the result is the same as before.
Report analyze(const Mesh& mesh, double weld_tol = 1e-6, bool weld_near = false);
// True when every coordinate divided by weld_tol is below 1e18, so a cell key and its neighbors fit in 64 bits.
bool weld_grid_ok(const Mesh& mesh, double weld_tol);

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
Mesh make_two_cubes(double size);       // a cube on the bed plus a second cube that floats above it
bool make_named(const std::string& kind, double size, Mesh& mesh);

// ---------- features in ops.cpp ----------

// Wavefront OBJ: "v" and "f" lines only. Polygons are split into a triangle fan.
// All "v" lines are read first, so a face can use a vertex defined after it. A trailing "\" joins
// the next line. A negative index counts back from the last vertex before the face line.
bool parse_obj(const std::string& data, Mesh& mesh, std::string& err);
// Read OBJ when the path ends in ".obj" (any case), else STL.
bool read_mesh(const std::string& path, Mesh& mesh, std::string& err);

// Mass properties. The center of mass uses the enclosed volume when the mesh is watertight
// and has a nonzero volume, else the surface area.
struct Props {
    std::size_t shells = 0;
    Vec3 center_of_mass{};
    std::string com_basis = "none";       // "volume", "surface" or "none"
    Vec3 principal_dims{};                // box size along the principal axes, largest first
    std::array<Vec3, 3> principal_axes{};  // unit axis for each entry of principal_dims
    bool clean = false;                   // set by --props-clean: computed on drop_bad_faces()
};
Props properties(const Mesh& mesh, const Report& r);

// Printability. Overhang: a face that is not on the bed (the lowest z) and whose surface is more than
// max_angle_deg from vertical while it faces down. Build volume: the bounding box must fit as placed.
struct Printability {
    bool has_overhang = false;
    double overhang_deg = 45.0;
    double overhang_area = 0.0;
    std::size_t overhang_faces = 0;
    bool has_build = false;
    Vec3 build{};
    bool fits = false;          // fits with the mesh as placed
    bool fits_rotated = false;  // fits after the axes are swapped in 90 degree steps
    bool has_self_intersect = false;
    bool self_intersect_skipped = false;  // the mesh has more triangles than the cap
    std::size_t self_intersect_cap = 0;
    std::size_t self_intersections = 0;
    bool has_size_table = false;  // print size_table() rows; marks use build when has_build is set
};
void overhang(const Mesh& mesh, double max_angle_deg, Printability& p);
void build_fit(const Report& r, const Vec3& build, Printability& p);

// Self-intersection: count the pairs of triangles (i < j) with overlapping bounding boxes and no shared
// welded vertex where an edge of one crosses the inside of the other (Moller-Trumbore, strict).
// Degenerate triangles are left out. Coplanar touching is not counted. When the mesh has more than
// max_tris triangles, skipped is set and the result is 0.
std::size_t count_self_intersections(const Mesh& mesh, double weld_tol, std::size_t max_tris, bool& skipped);
void self_intersect(const Mesh& mesh, double weld_tol, std::size_t max_tris, Printability& p);

// Unit size table: the bounding box size in mm if the file unit is mm, cm, m, in or ft (in that order).
// fits compares the size with build as placed, with the same rule as build_fit().
struct SizeRow {
    std::string unit;     // the unit the file is assumed to use
    double factor = 1.0;  // unit_factor(unit, "mm")
    Vec3 size_mm{};
    bool fits = false;
};
std::vector<SizeRow> size_table(const Report& r, const Vec3& build);

// Triangle quality over the triangles that are not degenerate (same rule as analyze()).
// Angles come from the law of cosines. A sliver has a minimum angle below sliver_deg.
struct Quality {
    double sliver_deg = 1.0;
    std::size_t measured = 0;  // triangles that are not degenerate
    double min_edge = 0.0;
    double max_edge = 0.0;
    double min_angle_deg = 0.0;
    std::size_t slivers = 0;
};
Quality triangle_quality(const Mesh& mesh, double weld_tol, double sliver_deg);

// Report output with optional extra blocks. Null pointers give the same text as format_text/format_json.
std::string format_text(const Report& r, const std::string& name, const std::string& format, const Props* props,
                        const Printability* print, const Quality* quality = nullptr);
std::string format_json(const Report& r, const std::string& name, const std::string& format, const Props* props,
                        const Printability* print, const Quality* quality = nullptr);

// One line per file for --table. A row with read_ok false shows its error in the last column.
struct TableRow {
    std::string name;
    bool read_ok = false;
    std::string format;
    Report report;
    std::string error;
};
// Header line, one aligned line per row, then a summary line "N files: P pass, F fail, U unreadable".
std::string format_table(const std::vector<TableRow>& rows);
// True when the mesh does not fit the build volume, or has self-intersections (when checked).
bool extra_defect(const Printability* print);

// Repair: drop degenerate and duplicate faces (same rules as analyze), make the winding consistent
// in each patch of faces joined by 2-face edges, turn closed patches outward, and rewrite all normals.
struct RepairStats {
    std::size_t removed_degenerate = 0;
    std::size_t removed_duplicate = 0;
    std::size_t flipped = 0;
    std::size_t normals_rewritten = 0;  // stored normals that changed
};
Mesh repair(const Mesh& mesh, double weld_tol, RepairStats& stats);

// Fill simple holes. Open edges (used by one kept face) are chained into loops in the face direction.
// A loop is skipped when a vertex has two outgoing open edges, the chain does not close, or it has more
// than max_edges edges. Each loop gets a fan around its centroid, wound against the open edges.
// The input triangles are kept as they are. filled is the number of loops filled.
Mesh fill_holes(const Mesh& mesh, double weld_tol, std::size_t max_edges, std::size_t& filled);

// Remove degenerate and duplicate faces with the same rules as analyze(). Nothing else changes.
Mesh drop_bad_faces(const Mesh& mesh, double weld_tol);

// Unit scale factor. Units: mm, cm, m, in, ft.
bool unit_factor(const std::string& from, const std::string& to, double& factor);
void scale_mesh(Mesh& mesh, double factor);  // factor must be > 0

// Orthographic wireframe: front (X-Z), top (X-Y) and right (Y-Z) views side by side.
std::string to_svg(const Mesh& mesh, double weld_tol = 1e-6);

}  // namespace stli
