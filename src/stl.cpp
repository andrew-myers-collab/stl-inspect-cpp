#include "stl.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <map>
#include <sstream>
#include <utility>

namespace stli {

static_assert(sizeof(float) == 4, "STL needs 32-bit floats");

// ---------- vector math (sub, cross and dot are in stl.h) ----------

Vec3 winding_normal(const Triangle& t) {
    Vec3 c = cross(sub(t.v[1], t.v[0]), sub(t.v[2], t.v[0]));
    double len = std::sqrt(dot(c, c));
    if (len == 0.0) return {0.0, 0.0, 0.0};
    return {c[0] / len, c[1] / len, c[2] / len};
}

Triangle make_triangle(const Vec3& a, const Vec3& b, const Vec3& c) {
    Triangle t;
    t.v[0] = a;
    t.v[1] = b;
    t.v[2] = c;
    t.normal = winding_normal(t);
    return t;
}

// ---------- binary helpers (little endian, independent of host order) ----------

static std::uint32_t rd_u32(const unsigned char* p) {
    return std::uint32_t(p[0]) | (std::uint32_t(p[1]) << 8) | (std::uint32_t(p[2]) << 16) |
           (std::uint32_t(p[3]) << 24);
}

static double rd_f32(const unsigned char* p) {
    std::uint32_t u = rd_u32(p);
    float f;
    std::memcpy(&f, &u, 4);
    return static_cast<double>(f);
}

static void wr_u32(std::string& out, std::uint32_t u) {
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<char>((u >> (8 * i)) & 0xFFu));
}

static void wr_f32(std::string& out, double d) {
    float f = static_cast<float>(d);
    std::uint32_t u;
    std::memcpy(&u, &f, 4);
    wr_u32(out, u);
}

static bool finite3(const Vec3& p) {
    return std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]);
}

// ---------- parsing ----------

static bool parse_binary(const unsigned char* p, std::uint32_t n, Mesh& mesh, std::string& err) {
    mesh.tris.clear();
    mesh.tris.reserve(n);
    for (std::uint32_t i = 0; i < n; ++i) {
        const unsigned char* rec = p + 84 + 50ull * i;
        Triangle t;
        for (int k = 0; k < 3; ++k) t.normal[k] = rd_f32(rec + 4 * k);
        for (int j = 0; j < 3; ++j)
            for (int k = 0; k < 3; ++k) t.v[j][k] = rd_f32(rec + 12 + 12 * j + 4 * k);
        if (!finite3(t.v[0]) || !finite3(t.v[1]) || !finite3(t.v[2])) {
            err = "triangle " + std::to_string(i) + " has a non-finite vertex";
            return false;
        }
        if (!finite3(t.normal)) t.normal = {0.0, 0.0, 0.0};
        mesh.tris.push_back(t);
    }
    mesh.format = "binary";
    return true;
}

static std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

static bool read3(std::istream& in, Vec3& p) { return static_cast<bool>(in >> p[0] >> p[1] >> p[2]); }

static bool parse_ascii(const std::string& data, Mesh& mesh, std::string& err) {
    mesh.tris.clear();
    std::istringstream in(data);
    std::string tok;
    Triangle t;
    int nv = 0;
    bool in_facet = false;
    while (in >> tok) {
        std::string k = lower(tok);
        std::string where = "facet " + std::to_string(mesh.tris.size());
        if (k == "facet") {
            if (in_facet) { err = where + ": 'facet' before 'endfacet'"; return false; }
            t = Triangle{};
            nv = 0;
            in_facet = true;
        } else if (k == "normal") {
            if (!in_facet || !read3(in, t.normal)) { err = where + ": bad 'normal' line"; return false; }
            if (!finite3(t.normal)) t.normal = {0.0, 0.0, 0.0};
        } else if (k == "vertex") {
            if (!in_facet || nv >= 3) { err = where + ": unexpected 'vertex'"; return false; }
            if (!read3(in, t.v[nv]) || !finite3(t.v[nv])) { err = where + ": bad 'vertex' line"; return false; }
            ++nv;
        } else if (k == "endfacet") {
            if (!in_facet || nv != 3) { err = where + ": facet does not have 3 vertices"; return false; }
            mesh.tris.push_back(t);
            in_facet = false;
        }
        // "solid", "outer", "loop", "endloop", "endsolid" and solid names need no action.
    }
    if (in_facet) { err = "file ends inside a facet"; return false; }
    mesh.format = "ascii";
    return true;
}

bool parse_stl(const std::string& data, Mesh& mesh, std::string& err) {
    const auto* p = reinterpret_cast<const unsigned char*>(data.data());
    // A binary file has an exact size. Check this first: binary headers can also start with "solid".
    if (data.size() >= 84) {
        std::uint32_t n = rd_u32(p + 80);
        if (84ull + 50ull * n == static_cast<unsigned long long>(data.size()))
            return parse_binary(p, n, mesh, err);
    }
    std::size_t i = data.find_first_not_of(" \t\r\n");
    if (i != std::string::npos && lower(data.substr(i, 5)) == "solid") return parse_ascii(data, mesh, err);
    err = "not an STL file (binary size check failed and no 'solid' keyword)";
    return false;
}

bool read_stl(const std::string& path, Mesh& mesh, std::string& err) {
    std::ifstream f(path, std::ios::binary);
    if (!f) { err = "cannot open file"; return false; }
    std::string data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    return parse_stl(data, mesh, err);
}

// ---------- writing ----------

std::string to_binary_stl(const Mesh& mesh) {
    std::string out(80, ' ');
    const char* tag = "binary STL written by stl-inspect (synthetic)";
    std::memcpy(&out[0], tag, std::strlen(tag));
    wr_u32(out, static_cast<std::uint32_t>(mesh.tris.size()));
    for (const Triangle& t : mesh.tris) {
        for (int k = 0; k < 3; ++k) wr_f32(out, t.normal[k]);
        for (int j = 0; j < 3; ++j)
            for (int k = 0; k < 3; ++k) wr_f32(out, t.v[j][k]);
        out.push_back('\0');  // 2-byte attribute count = 0
        out.push_back('\0');
    }
    return out;
}

static std::string num(double x) {
    if (x == 0.0) x = 0.0;  // print -0 as 0
    std::ostringstream s;
    s << std::setprecision(9) << x;
    return s.str();
}

std::string to_ascii_stl(const Mesh& mesh, const std::string& name) {
    std::ostringstream o;
    o << "solid " << name << "\n";
    for (const Triangle& t : mesh.tris) {
        o << "  facet normal " << num(t.normal[0]) << ' ' << num(t.normal[1]) << ' ' << num(t.normal[2]) << "\n";
        o << "    outer loop\n";
        for (const Vec3& p : t.v) o << "      vertex " << num(p[0]) << ' ' << num(p[1]) << ' ' << num(p[2]) << "\n";
        o << "    endloop\n  endfacet\n";
    }
    o << "endsolid " << name << "\n";
    return o.str();
}

bool write_stl(const std::string& path, const Mesh& mesh, bool ascii, std::string& err) {
    std::ofstream f(path, std::ios::binary);
    if (!f) { err = "cannot create file"; return false; }
    std::string data = ascii ? to_ascii_stl(mesh, "stl_inspect_synthetic") : to_binary_stl(mesh);
    f.write(data.data(), static_cast<std::streamsize>(data.size()));
    if (!f) { err = "write failed"; return false; }
    return true;
}

// ---------- analysis ----------

std::vector<std::string> Report::defects() const {
    std::vector<std::string> d;
    if (triangles == 0) d.push_back("empty mesh");
    if (degenerate) d.push_back("degenerate triangles");
    if (duplicate) d.push_back("duplicate triangles");
    if (open_edges) d.push_back("open edges");
    if (nonmanifold_edges) d.push_back("non-manifold edges");
    if (orientation_conflicts) d.push_back("orientation conflicts");
    if (inverted_faces) d.push_back("inverted faces");
    if (inside_out) d.push_back("mesh inside out");
    if (normal_mismatch) d.push_back("stored normals disagree with winding");
    return d;
}

namespace {
struct EdgeUse {
    std::size_t face;
    bool forward;  // true when the face walks the edge from the lower to the higher vertex id
};

using CellKey = std::array<long long, 3>;

CellKey cell_key(const Vec3& p, double tol) {
    return CellKey{std::llround(p[0] / tol), std::llround(p[1] / tol), std::llround(p[2] / tol)};
}

// Put every grid cell into ids in first-use order. Then join two cells that are the same or neighbors
// (27 cells) when their first points are at most tol apart. Returns cell id -> merged vertex id, numbered
// in first-use order; count gets the number of merged vertices.
std::vector<std::size_t> near_merge(const Mesh& mesh, double tol, std::map<CellKey, std::size_t>& ids,
                                    std::size_t& count) {
    std::vector<Vec3> pos;  // first point of each cell
    for (const Triangle& t : mesh.tris)
        for (const Vec3& p : t.v)
            if (ids.emplace(cell_key(p, tol), ids.size()).second) pos.push_back(p);

    std::vector<std::size_t> parent(pos.size());
    for (std::size_t i = 0; i < parent.size(); ++i) parent[i] = i;
    auto root = [&parent](std::size_t x) {
        while (parent[x] != x) x = parent[x] = parent[parent[x]];
        return x;
    };
    const double tol_sq = tol * tol;
    for (const auto& kv : ids) {
        const std::size_t a = kv.second;
        for (long long dx = -1; dx <= 1; ++dx)
            for (long long dy = -1; dy <= 1; ++dy)
                for (long long dz = -1; dz <= 1; ++dz) {
                    CellKey k{kv.first[0] + dx, kv.first[1] + dy, kv.first[2] + dz};
                    auto it = ids.find(k);
                    if (it == ids.end() || it->second <= a) continue;  // look at each pair once
                    Vec3 d = sub(pos[a], pos[it->second]);
                    if (dot(d, d) <= tol_sq) parent[root(it->second)] = root(a);
                }
    }

    // Number the roots in first-use order. pos.size() marks a root without a number.
    std::vector<std::size_t> number(pos.size(), pos.size());
    std::vector<std::size_t> out(pos.size());
    count = 0;
    for (std::size_t i = 0; i < pos.size(); ++i) {
        std::size_t rt = root(i);
        if (number[rt] == pos.size()) number[rt] = count++;
        out[i] = number[rt];
    }
    return out;
}
}  // namespace

bool weld_grid_ok(const Mesh& mesh, double weld_tol) {
    if (!(weld_tol > 0.0)) weld_tol = 1e-6;
    for (const Triangle& t : mesh.tris)
        for (const Vec3& p : t.v)
            for (int k = 0; k < 3; ++k)
                if (!(std::fabs(p[k] / weld_tol) < 1e18)) return false;
    return true;
}

Report analyze(const Mesh& mesh, double weld_tol, bool weld_near) {
    Report r;
    r.triangles = mesh.tris.size();
    if (mesh.tris.empty()) return r;
    if (!(weld_tol > 0.0)) weld_tol = 1e-6;

    r.bbox_min = r.bbox_max = mesh.tris[0].v[0];

    // Weld vertices on a grid of size weld_tol. With weld_near, close points in neighbor cells merge too.
    std::map<CellKey, std::size_t> ids;
    std::vector<std::size_t> merged;  // cell id -> merged vertex id (weld_near only)
    std::size_t merged_count = 0;
    if (weld_near && weld_grid_ok(mesh, weld_tol)) merged = near_merge(mesh, weld_tol, ids, merged_count);
    auto id_of = [&](const Vec3& p) {
        std::size_t c = ids.emplace(cell_key(p, weld_tol), ids.size()).first->second;
        return merged.empty() ? c : merged[c];
    };

    std::map<std::array<std::size_t, 3>, bool> seen;  // sorted vertex ids of kept faces
    std::vector<std::array<std::size_t, 3>> faces;     // oriented vertex ids of kept faces

    for (const Triangle& t : mesh.tris) {
        for (const Vec3& p : t.v)
            for (int k = 0; k < 3; ++k) {
                r.bbox_min[k] = std::min(r.bbox_min[k], p[k]);
                r.bbox_max[k] = std::max(r.bbox_max[k], p[k]);
            }

        Vec3 e1 = sub(t.v[1], t.v[0]);
        Vec3 e2 = sub(t.v[2], t.v[0]);
        Vec3 e3 = sub(t.v[2], t.v[1]);
        Vec3 c = cross(e1, e2);
        double len = std::sqrt(dot(c, c));
        r.surface_area += 0.5 * len;
        r.signed_volume += dot(t.v[0], cross(t.v[1], t.v[2])) / 6.0;

        std::array<std::size_t, 3> f{id_of(t.v[0]), id_of(t.v[1]), id_of(t.v[2])};
        double max_edge_sq = std::max(dot(e1, e1), std::max(dot(e2, e2), dot(e3, e3)));
        bool merged = f[0] == f[1] || f[1] == f[2] || f[0] == f[2];
        if (merged || len <= 1e-12 * max_edge_sq) {
            ++r.degenerate;  // degenerate faces are left out of the topology checks
            continue;
        }
        if (dot(t.normal, t.normal) > 0.0 && dot(t.normal, c) < 0.0) ++r.normal_mismatch;

        std::array<std::size_t, 3> key = f;
        std::sort(key.begin(), key.end());
        if (!seen.emplace(key, true).second) {
            ++r.duplicate;  // only the first copy goes into the topology checks
            continue;
        }
        faces.push_back(f);
    }
    r.unique_vertices = merged.empty() ? ids.size() : merged_count;

    // Count how many kept faces use each undirected edge.
    std::map<std::pair<std::size_t, std::size_t>, std::vector<EdgeUse>> edges;
    for (std::size_t fi = 0; fi < faces.size(); ++fi) {
        for (int j = 0; j < 3; ++j) {
            std::size_t a = faces[fi][j];
            std::size_t b = faces[fi][(j + 1) % 3];
            edges[{std::min(a, b), std::max(a, b)}].push_back({fi, a < b});
        }
    }
    r.edges = edges.size();

    // Shells: join the faces on each edge with union-find, then count the roots.
    std::vector<std::size_t> parent(faces.size());
    for (std::size_t i = 0; i < parent.size(); ++i) parent[i] = i;
    auto root = [&parent](std::size_t x) {
        while (parent[x] != x) x = parent[x] = parent[parent[x]];
        return x;
    };
    for (const auto& kv : edges)
        for (std::size_t k = 1; k < kv.second.size(); ++k) parent[root(kv.second[k].face)] = root(kv.second[0].face);
    for (std::size_t i = 0; i < parent.size(); ++i)
        if (root(i) == i) ++r.shells;

    // Neighbors across 2-face edges. "same" means both faces walk the edge the same way.
    std::vector<std::vector<std::pair<std::size_t, bool>>> adj(faces.size());
    for (const auto& kv : edges) {
        const std::vector<EdgeUse>& u = kv.second;
        if (u.size() == 1) {
            ++r.open_edges;
        } else if (u.size() > 2) {
            ++r.nonmanifold_edges;
        } else {
            bool same = u[0].forward == u[1].forward;
            if (same) ++r.orientation_conflicts;
            adj[u[0].face].push_back({u[1].face, same});
            adj[u[1].face].push_back({u[0].face, same});
        }
    }

    // Walk each connected patch and give each face a flip flag relative to the first face.
    // The smaller group in each patch counts as inverted.
    std::vector<int> flip(faces.size(), -1);
    for (std::size_t s = 0; s < faces.size(); ++s) {
        if (flip[s] != -1) continue;
        std::size_t count[2] = {1, 0};
        flip[s] = 0;
        std::deque<std::size_t> queue{s};
        while (!queue.empty()) {
            std::size_t f = queue.front();
            queue.pop_front();
            for (const auto& nb : adj[f]) {
                if (flip[nb.first] != -1) continue;
                flip[nb.first] = flip[f] ^ (nb.second ? 1 : 0);
                ++count[flip[nb.first]];
                queue.push_back(nb.first);
            }
        }
        r.inverted_faces += std::min(count[0], count[1]);
    }

    r.watertight = !faces.empty() && r.open_edges == 0 && r.nonmanifold_edges == 0;
    // A closed, consistent mesh with negative volume has every normal pointing inward.
    if (r.watertight && r.orientation_conflicts == 0 && r.signed_volume < 0.0) {
        r.inside_out = true;
        r.inverted_faces = faces.size();
    }
    return r;
}

// ---------- output ----------

std::string json_escape(const std::string& s) {
    std::ostringstream o;
    for (char ch : s) {
        unsigned char c = static_cast<unsigned char>(ch);
        if (ch == '"') o << "\\\"";
        else if (ch == '\\') o << "\\\\";
        else if (ch == '\n') o << "\\n";
        else if (ch == '\r') o << "\\r";
        else if (ch == '\t') o << "\\t";
        else if (c < 0x20) o << "\\u" << std::hex << std::setw(4) << std::setfill('0') << int(c) << std::dec;
        else o << ch;
    }
    return o.str();
}

static std::string jnum(double x) { return std::isfinite(x) ? num(x) : "null"; }

static std::string vec(const Vec3& v, const char* sep) {
    return num(v[0]) + sep + num(v[1]) + sep + num(v[2]);
}

static std::string join(const std::vector<std::string>& v, const std::string& sep) {
    std::string out;
    for (std::size_t i = 0; i < v.size(); ++i) out += (i ? sep : "") + v[i];
    return out;
}

static bool too_big(const Printability* print) { return print && print->has_build && !print->fits; }

static bool self_crossing(const Printability* print) {
    return print && print->has_self_intersect && !print->self_intersect_skipped && print->self_intersections > 0;
}

bool extra_defect(const Printability* print) { return too_big(print) || self_crossing(print); }

static std::vector<std::string> all_defects(const Report& r, const Printability* print) {
    std::vector<std::string> d = r.defects();
    if (too_big(print)) d.push_back("exceeds build volume");
    if (self_crossing(print)) d.push_back("self-intersections");
    return d;
}

std::string format_text(const Report& r, const std::string& name, const std::string& format) {
    return format_text(r, name, format, nullptr, nullptr);
}

std::string format_json(const Report& r, const std::string& name, const std::string& format) {
    return format_json(r, name, format, nullptr, nullptr);
}

// "  label:" padded with spaces to the value column (25 characters).
static std::string label(const std::string& text) {
    std::string s = "  " + text + ":";
    if (s.size() < 25) s.resize(25, ' ');
    else s += ' ';
    return s;
}

std::string format_text(const Report& r, const std::string& name, const std::string& format, const Props* props,
                        const Printability* print, const Quality* quality) {
    std::ostringstream o;
    Vec3 size = sub(r.bbox_max, r.bbox_min);
    auto yn = [](bool b) { return b ? "yes" : "no"; };
    o << "File: " << name << " (" << format << ")\n"
      << "  Triangles:             " << r.triangles << "\n"
      << "  Unique vertices:       " << r.unique_vertices << "\n"
      << "  Edges:                 " << r.edges << "\n"
      << "  Bounding box min:      " << vec(r.bbox_min, " ") << "\n"
      << "  Bounding box max:      " << vec(r.bbox_max, " ") << "\n"
      << "  Size:                  " << vec(size, " x ") << "\n"
      << "  Surface area:          " << num(r.surface_area) << "\n"
      << "  Signed volume:         " << num(r.signed_volume) << "\n"
      << "  Degenerate triangles:  " << r.degenerate << "\n"
      << "  Duplicate triangles:   " << r.duplicate << "\n"
      << "  Open edges:            " << r.open_edges << "\n"
      << "  Non-manifold edges:    " << r.nonmanifold_edges << "\n"
      << "  Watertight:            " << yn(r.watertight) << "\n"
      << "  Orientation conflicts: " << r.orientation_conflicts << "\n"
      << "  Inverted faces:        " << r.inverted_faces << (r.inside_out ? " (mesh is inside out)" : "") << "\n"
      << "  Normal mismatches:     " << r.normal_mismatch << "\n";
    if (props) {
        o << "  Shells:                " << props->shells << "\n"
          << "  Center of mass:        " << vec(props->center_of_mass, " ") << " (" << props->com_basis << ")\n"
          << "  Principal dims:        " << vec(props->principal_dims, " x ") << "\n";
        if (props->clean) o << "  Props clean:           yes\n";
    }
    if (print && print->has_overhang) {
        o << "  Overhang area:         " << num(print->overhang_area) << " (" << print->overhang_faces
          << " faces past " << num(print->overhang_deg) << " deg)\n";
    }
    if (print && print->has_build) {
        o << "  Build volume:          " << vec(print->build, " x ") << ": "
          << (print->fits ? "fits" : print->fits_rotated ? "fits only when rotated" : "does not fit") << "\n";
    }
    if (print && print->has_self_intersect) {
        o << "  Self-intersections:    ";
        if (print->self_intersect_skipped) o << "skipped (" << print->self_intersect_cap << " triangles cap)";
        else o << print->self_intersections;
        o << "\n";
    }
    if (print && print->has_size_table) {
        for (const SizeRow& row : size_table(r, print->build)) {
            o << label("Size if " + row.unit) << vec(row.size_mm, " x ") << " mm";
            if (print->has_build) o << ": " << (row.fits ? "fits" : "too big");
            o << "\n";
        }
    }
    if (quality) {
        if (quality->measured == 0) {
            o << "  Triangle quality:      n/a (no valid triangles)\n";
        } else {
            o << "  Edge length min/max:   " << num(quality->min_edge) << " / " << num(quality->max_edge) << "\n"
              << "  Min angle:             " << num(quality->min_angle_deg) << " deg\n"
              << "  Sliver triangles:      " << quality->slivers << " (min angle below " << num(quality->sliver_deg)
              << " deg)\n";
        }
    }
    std::vector<std::string> d = all_defects(r, print);
    o << "  Result:                " << (d.empty() ? std::string("PASS") : "FAIL (" + join(d, ", ") + ")") << "\n";
    return o.str();
}

std::string format_json(const Report& r, const std::string& name, const std::string& format, const Props* props,
                        const Printability* print, const Quality* quality) {
    std::ostringstream o;
    std::vector<std::string> d = all_defects(r, print);
    for (std::string& s : d) s = "\"" + json_escape(s) + "\"";
    auto jv = [](const Vec3& v) { return "[" + jnum(v[0]) + ", " + jnum(v[1]) + ", " + jnum(v[2]) + "]"; };
    auto tf = [](bool b) { return b ? "true" : "false"; };
    o << "{\"file\": \"" << json_escape(name) << "\", "
      << "\"format\": \"" << json_escape(format) << "\", "
      << "\"triangles\": " << r.triangles << ", "
      << "\"unique_vertices\": " << r.unique_vertices << ", "
      << "\"edges\": " << r.edges << ", "
      << "\"bbox_min\": " << jv(r.bbox_min) << ", "
      << "\"bbox_max\": " << jv(r.bbox_max) << ", "
      << "\"surface_area\": " << jnum(r.surface_area) << ", "
      << "\"signed_volume\": " << jnum(r.signed_volume) << ", "
      << "\"degenerate_triangles\": " << r.degenerate << ", "
      << "\"duplicate_triangles\": " << r.duplicate << ", "
      << "\"open_edges\": " << r.open_edges << ", "
      << "\"nonmanifold_edges\": " << r.nonmanifold_edges << ", "
      << "\"watertight\": " << tf(r.watertight) << ", "
      << "\"orientation_conflicts\": " << r.orientation_conflicts << ", "
      << "\"inverted_faces\": " << r.inverted_faces << ", "
      << "\"inside_out\": " << tf(r.inside_out) << ", "
      << "\"normal_mismatches\": " << r.normal_mismatch << ", ";
    if (props) {
        o << "\"shells\": " << props->shells << ", "
          << "\"center_of_mass\": " << jv(props->center_of_mass) << ", "
          << "\"center_of_mass_basis\": \"" << json_escape(props->com_basis) << "\", "
          << "\"principal_dims\": " << jv(props->principal_dims) << ", ";
        if (props->clean) o << "\"props_clean\": true, ";
    }
    if (print && print->has_overhang) {
        o << "\"overhang_deg\": " << jnum(print->overhang_deg) << ", "
          << "\"overhang_area\": " << jnum(print->overhang_area) << ", "
          << "\"overhang_faces\": " << print->overhang_faces << ", ";
    }
    if (print && print->has_build) {
        o << "\"build_volume\": " << jv(print->build) << ", "
          << "\"fits_build_volume\": " << tf(print->fits) << ", "
          << "\"fits_build_volume_rotated\": " << tf(print->fits_rotated) << ", ";
    }
    if (print && print->has_self_intersect) {
        o << "\"self_intersections\": ";
        if (print->self_intersect_skipped) o << "null";  // the cap was reached
        else o << print->self_intersections;
        o << ", ";
    }
    if (print && print->has_size_table) {
        std::vector<std::string> rows;
        for (const SizeRow& row : size_table(r, print->build)) {
            std::string s = "{\"unit\": \"" + json_escape(row.unit) + "\", \"factor\": " + jnum(row.factor) +
                            ", \"size_mm\": " + jv(row.size_mm);
            if (print->has_build) s += std::string(", \"fits\": ") + tf(row.fits);
            rows.push_back(s + "}");
        }
        o << "\"size_table\": [" << join(rows, ", ") << "], ";
    }
    if (quality) {
        o << "\"quality\": ";
        if (quality->measured == 0) {
            o << "null";  // no triangle to measure
        } else {
            o << "{\"triangles\": " << quality->measured << ", "
              << "\"min_edge\": " << jnum(quality->min_edge) << ", "
              << "\"max_edge\": " << jnum(quality->max_edge) << ", "
              << "\"min_angle_deg\": " << jnum(quality->min_angle_deg) << ", "
              << "\"sliver_deg\": " << jnum(quality->sliver_deg) << ", "
              << "\"slivers\": " << quality->slivers << "}";
        }
        o << ", ";
    }
    o << "\"pass\": " << tf(d.empty()) << ", "
      << "\"defects\": [" << join(d, ", ") << "]}";
    return o.str();
}

std::string format_table(const std::vector<TableRow>& rows) {
    // Build all cells first, so each column can take the width of its longest cell.
    std::vector<std::vector<std::string>> cells;
    cells.push_back({"name", "format", "triangles", "shells", "watertight", "defects"});
    std::size_t pass = 0, fail = 0, unreadable = 0;
    for (const TableRow& row : rows) {
        if (!row.read_ok) {
            ++unreadable;
            cells.push_back({row.name, "-", "-", "-", "-", "error: " + row.error});
            continue;
        }
        const Report& r = row.report;
        std::vector<std::string> d = r.defects();
        if (d.empty()) ++pass;
        else ++fail;
        cells.push_back({row.name, row.format, std::to_string(r.triangles), std::to_string(r.shells),
                         r.watertight ? "yes" : "no", d.empty() ? std::string("none") : join(d, ", ")});
    }
    std::vector<std::size_t> width(6, 0);
    for (const auto& line : cells)
        for (std::size_t c = 0; c < line.size(); ++c) width[c] = std::max(width[c], line[c].size());
    std::string out;
    for (const auto& line : cells) {
        for (std::size_t c = 0; c + 1 < line.size(); ++c) {
            std::string cell = line[c];
            cell.resize(width[c] + 2, ' ');  // two spaces between columns
            out += cell;
        }
        out += line.back() + "\n";
    }
    out += std::to_string(rows.size()) + " files: " + std::to_string(pass) + " pass, " + std::to_string(fail) +
           " fail, " + std::to_string(unreadable) + " unreadable\n";
    return out;
}

// ---------- synthetic meshes ----------

Mesh make_cube(double s) {
    // Each face lists 4 corners counter-clockwise as seen from outside.
    static const int quads[6][4][3] = {
        {{0, 0, 0}, {0, 1, 0}, {1, 1, 0}, {1, 0, 0}},  // bottom (-z)
        {{0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1}},  // top (+z)
        {{0, 0, 0}, {1, 0, 0}, {1, 0, 1}, {0, 0, 1}},  // front (-y)
        {{0, 1, 0}, {0, 1, 1}, {1, 1, 1}, {1, 1, 0}},  // back (+y)
        {{0, 0, 0}, {0, 0, 1}, {0, 1, 1}, {0, 1, 0}},  // left (-x)
        {{1, 0, 0}, {1, 1, 0}, {1, 1, 1}, {1, 0, 1}},  // right (+x)
    };
    Mesh m;
    for (const auto& q : quads) {
        Vec3 p[4];
        for (int i = 0; i < 4; ++i) p[i] = {s * q[i][0], s * q[i][1], s * q[i][2]};
        m.tris.push_back(make_triangle(p[0], p[1], p[2]));
        m.tris.push_back(make_triangle(p[0], p[2], p[3]));
    }
    return m;
}

Mesh make_cube_with_hole(double s) {
    Mesh m = make_cube(s);
    m.tris.erase(m.tris.begin() + 2, m.tris.begin() + 4);  // remove the top face
    return m;
}

Mesh make_flipped_face(double s) {
    Mesh m = make_cube(s);
    for (int i = 2; i < 4; ++i) {  // reverse the winding of the top face
        const Triangle& t = m.tris[i];
        m.tris[i] = make_triangle(t.v[0], t.v[2], t.v[1]);
    }
    return m;
}

Mesh make_two_cubes(double s) {
    Mesh m = make_cube(s);
    Mesh top = make_cube(s);
    for (Triangle& t : top.tris)
        for (Vec3& p : t.v) {
            p[0] += 2.0 * s;  // two sizes along x and up, so the second cube floats
            p[2] += 2.0 * s;
        }
    m.tris.insert(m.tris.end(), top.tris.begin(), top.tris.end());
    return m;
}

bool make_named(const std::string& kind, double size, Mesh& mesh) {
    if (kind == "cube") mesh = make_cube(size);
    else if (kind == "cube-hole") mesh = make_cube_with_hole(size);
    else if (kind == "flipped-face") mesh = make_flipped_face(size);
    else if (kind == "two-cubes") mesh = make_two_cubes(size);
    else return false;
    return true;
}

}  // namespace stli
