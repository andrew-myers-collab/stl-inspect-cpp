// Features built on the core reader: OBJ input, mass properties, printability, repair, units, SVG.
#include "stl.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <utility>

namespace stli {

namespace {

bool finite_vec(const Vec3& p) { return std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]); }

// Snap vertices to a grid of size tol and give each grid cell one id. Same rule as analyze().
struct Welder {
    double tol;
    std::map<std::array<long long, 3>, std::size_t> ids;
    explicit Welder(double t) : tol(t > 0.0 ? t : 1e-6) {}
    std::size_t operator()(const Vec3& p) {
        std::array<long long, 3> key{std::llround(p[0] / tol), std::llround(p[1] / tol), std::llround(p[2] / tol)};
        return ids.emplace(key, ids.size()).first->second;
    }
};

// Same degenerate rule as analyze(): two corners weld together, or the area is almost zero.
bool degenerate(const Triangle& t, const std::array<std::size_t, 3>& f) {
    Vec3 e1 = sub(t.v[1], t.v[0]);
    Vec3 e2 = sub(t.v[2], t.v[0]);
    Vec3 e3 = sub(t.v[2], t.v[1]);
    Vec3 c = cross(e1, e2);
    double len = std::sqrt(dot(c, c));
    double max_edge_sq = std::max(dot(e1, e1), std::max(dot(e2, e2), dot(e3, e3)));
    return f[0] == f[1] || f[1] == f[2] || f[0] == f[2] || len <= 1e-12 * max_edge_sq;
}

double tet_volume(const Triangle& t) { return dot(t.v[0], cross(t.v[1], t.v[2])) / 6.0; }

}  // namespace

// ---------- OBJ reader ----------

// Read the vertex part of a face token ("7", "7/2", "7//3", "-1/2/3") as a 0-based index.
// nverts is the total vertex count; nbefore is the count of vertices read before the face line.
static bool obj_index(const std::string& tok, std::size_t nverts, std::size_t nbefore, std::size_t& out) {
    std::string head = tok.substr(0, tok.find('/'));
    if (head.empty()) return false;
    char* end = nullptr;
    long long i = std::strtoll(head.c_str(), &end, 10);
    if (*end != '\0' || i == 0) return false;
    long long n = static_cast<long long>(nverts);
    // A negative index counts back from the last vertex before the face line.
    long long idx = i > 0 ? i - 1 : static_cast<long long>(nbefore) + i;
    if (idx < 0 || idx >= n) return false;
    out = static_cast<std::size_t>(idx);
    return true;
}

namespace {
struct ObjFace {
    std::size_t line;    // first physical line of the face
    std::size_t before;  // vertices read before this face line
    std::vector<std::string> toks;
};

void strip_cr(std::string& s) {
    if (!s.empty() && s.back() == '\r') s.pop_back();
}
}  // namespace

bool parse_obj(const std::string& data, Mesh& mesh, std::string& err) {
    mesh.tris.clear();
    std::vector<Vec3> verts;
    std::vector<ObjFace> faces;
    std::istringstream in(data);
    std::string line, part;
    std::size_t lineno = 0;
    // Pass 1: read all "v" lines and keep the "f" lines for pass 2.
    while (std::getline(in, line)) {
        std::size_t first = ++lineno;
        strip_cr(line);
        while (!line.empty() && line.back() == '\\') {  // a trailing "\" joins the next line
            line.pop_back();
            if (!std::getline(in, part)) break;
            ++lineno;
            strip_cr(part);
            line += ' ';
            line += part;
        }
        std::size_t hash = line.find('#');
        if (hash != std::string::npos) line.erase(hash);
        std::istringstream ls(line);
        std::string key;
        if (!(ls >> key)) continue;
        if (key == "v") {
            Vec3 p{};
            if (!(ls >> p[0] >> p[1] >> p[2]) || !finite_vec(p)) {
                err = "line " + std::to_string(first) + ": bad 'v' line";
                return false;
            }
            verts.push_back(p);
        } else if (key == "f") {
            ObjFace face;
            face.line = first;
            face.before = verts.size();
            std::string tok;
            while (ls >> tok) face.toks.push_back(tok);
            faces.push_back(face);
        }
        // vt, vn, o, g, s, usemtl, mtllib and other lines need no action.
    }
    // Pass 2: resolve the face indices against all vertices.
    for (const ObjFace& face : faces) {
        std::string where = "line " + std::to_string(face.line);
        std::vector<std::size_t> idx;
        for (const std::string& tok : face.toks) {
            std::size_t i = 0;
            if (!obj_index(tok, verts.size(), face.before, i)) {
                err = where + ": bad face index '" + tok + "'";
                return false;
            }
            idx.push_back(i);
        }
        if (idx.size() < 3) {
            err = where + ": face needs 3 or more vertices";
            return false;
        }
        for (std::size_t k = 1; k + 1 < idx.size(); ++k)
            mesh.tris.push_back(make_triangle(verts[idx[0]], verts[idx[k]], verts[idx[k + 1]]));
    }
    mesh.format = "obj";
    return true;
}

bool read_mesh(const std::string& path, Mesh& mesh, std::string& err) {
    std::string ext = path.size() >= 4 ? path.substr(path.size() - 4) : std::string();
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (ext != ".obj") return read_stl(path, mesh, err);
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        err = "cannot open file";
        return false;
    }
    std::string data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    return parse_obj(data, mesh, err);
}

// ---------- mass properties ----------

// Jacobi rotations for a symmetric 3x3 matrix. The columns of v become the eigenvectors.
static void jacobi(double a[3][3], double v[3][3]) {
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) v[i][j] = (i == j) ? 1.0 : 0.0;
    for (int sweep = 0; sweep < 50; ++sweep) {
        double off = std::fabs(a[0][1]) + std::fabs(a[0][2]) + std::fabs(a[1][2]);
        double diag = std::fabs(a[0][0]) + std::fabs(a[1][1]) + std::fabs(a[2][2]);
        if (off <= 1e-15 * diag) return;
        for (int p = 0; p < 2; ++p) {
            for (int q = p + 1; q < 3; ++q) {
                double apq = a[p][q];
                // Skip noise. This also keeps equal eigenvalues on the world axes.
                if (std::fabs(apq) <= 1e-12 * (std::fabs(a[p][p]) + std::fabs(a[q][q]))) continue;
                double theta = (a[q][q] - a[p][p]) / (2.0 * apq);
                double t = (theta >= 0.0 ? 1.0 : -1.0) / (std::fabs(theta) + std::sqrt(theta * theta + 1.0));
                double c = 1.0 / std::sqrt(t * t + 1.0);
                double s = t * c;
                for (int k = 0; k < 3; ++k) {
                    double akp = a[k][p], akq = a[k][q];
                    a[k][p] = c * akp - s * akq;
                    a[k][q] = s * akp + c * akq;
                }
                for (int k = 0; k < 3; ++k) {
                    double apk = a[p][k], aqk = a[q][k];
                    a[p][k] = c * apk - s * aqk;
                    a[q][k] = s * apk + c * aqk;
                }
                for (int k = 0; k < 3; ++k) {
                    double vkp = v[k][p], vkq = v[k][q];
                    v[k][p] = c * vkp - s * vkq;
                    v[k][q] = s * vkp + c * vkq;
                }
            }
        }
    }
}

// Size of the box around all vertices along three axes.
static Vec3 extents(const Mesh& mesh, const std::array<Vec3, 3>& axes) {
    Vec3 lo, hi;
    lo.fill(std::numeric_limits<double>::infinity());
    hi.fill(-std::numeric_limits<double>::infinity());
    for (const Triangle& t : mesh.tris)
        for (const Vec3& p : t.v)
            for (int k = 0; k < 3; ++k) {
                double d = dot(p, axes[k]);
                lo[k] = std::min(lo[k], d);
                hi[k] = std::max(hi[k], d);
            }
    return {hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]};
}

Props properties(const Mesh& mesh, const Report& r) {
    Props p;
    p.shells = r.shells;
    if (mesh.tris.empty()) return p;

    double area = 0.0, vol = 0.0;
    Vec3 area_c{}, vol_c{};
    double m2[3][3] = {};  // second moment of the surface about the origin
    for (const Triangle& t : mesh.tris) {
        const Vec3& a = t.v[0];
        const Vec3& b = t.v[1];
        const Vec3& c = t.v[2];
        Vec3 n = cross(sub(b, a), sub(c, a));
        double ar = 0.5 * std::sqrt(dot(n, n));
        double v = tet_volume(t);
        Vec3 s{a[0] + b[0] + c[0], a[1] + b[1] + c[1], a[2] + b[2] + c[2]};
        area += ar;
        vol += v;
        for (int i = 0; i < 3; ++i) {
            area_c[i] += ar * s[i] / 3.0;
            vol_c[i] += v * s[i] / 4.0;  // tetrahedron centroid: (origin + a + b + c) / 4
            for (int j = 0; j < 3; ++j)
                m2[i][j] += ar / 12.0 * (a[i] * a[j] + b[i] * b[j] + c[i] * c[j] + s[i] * s[j]);
        }
    }

    if (r.watertight && std::fabs(vol) > 1e-9 * std::pow(area, 1.5)) {
        for (int i = 0; i < 3; ++i) p.center_of_mass[i] = vol_c[i] / vol;
        p.com_basis = "volume";
    } else if (area > 0.0) {
        for (int i = 0; i < 3; ++i) p.center_of_mass[i] = area_c[i] / area;
        p.com_basis = "surface";
    }

    // Principal axes from the surface covariance. Use the world axes when their box is not larger.
    std::array<Vec3, 3> world{{{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}}};
    std::array<Vec3, 3> axes = world;
    Vec3 dims = extents(mesh, world);
    if (area > 0.0) {
        double cov[3][3], v[3][3];
        Vec3 ac{area_c[0] / area, area_c[1] / area, area_c[2] / area};
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) cov[i][j] = m2[i][j] / area - ac[i] * ac[j];
        jacobi(cov, v);
        std::array<Vec3, 3> pca;
        for (int k = 0; k < 3; ++k) pca[k] = {v[0][k], v[1][k], v[2][k]};
        Vec3 pd = extents(mesh, pca);
        if (pd[0] * pd[1] * pd[2] < dims[0] * dims[1] * dims[2] * (1.0 - 1e-9)) {
            axes = pca;
            dims = pd;
        }
    }
    int order[3] = {0, 1, 2};
    std::sort(order, order + 3, [&dims](int x, int y) { return dims[x] > dims[y]; });
    for (int k = 0; k < 3; ++k) {
        p.principal_dims[k] = dims[order[k]];
        p.principal_axes[k] = axes[order[k]];
    }
    return p;
}

// ---------- printability ----------

void overhang(const Mesh& mesh, double max_angle_deg, Printability& p) {
    p.has_overhang = true;
    p.overhang_deg = max_angle_deg;
    p.overhang_area = 0.0;
    p.overhang_faces = 0;
    if (mesh.tris.empty()) return;
    double zmin = mesh.tris[0].v[0][2], zmax = zmin;
    for (const Triangle& t : mesh.tris)
        for (const Vec3& v : t.v) {
            zmin = std::min(zmin, v[2]);
            zmax = std::max(zmax, v[2]);
        }
    double bed = zmin + 1e-6 * (1.0 + (zmax - zmin));
    // A face is past the angle when its unit normal z is below -sin(angle).
    double limit = -std::sin(max_angle_deg * std::acos(-1.0) / 180.0);
    for (const Triangle& t : mesh.tris) {
        Vec3 n = cross(sub(t.v[1], t.v[0]), sub(t.v[2], t.v[0]));
        double len = std::sqrt(dot(n, n));
        if (len == 0.0) continue;
        double top = std::max(t.v[0][2], std::max(t.v[1][2], t.v[2][2]));
        if (top <= bed) continue;  // the face sits on the bed
        if (n[2] / len < limit) {
            p.overhang_area += 0.5 * len;
            ++p.overhang_faces;
        }
    }
}

void build_fit(const Report& r, const Vec3& build, Printability& p) {
    p.has_build = true;
    p.build = build;
    Vec3 size = sub(r.bbox_max, r.bbox_min);
    p.fits = size[0] <= build[0] && size[1] <= build[1] && size[2] <= build[2];
    Vec3 s = size, b = build;
    std::sort(s.begin(), s.end());
    std::sort(b.begin(), b.end());
    p.fits_rotated = s[0] <= b[0] && s[1] <= b[1] && s[2] <= b[2];
}

// ---------- self-intersection ----------

namespace {

// Segment p -> q against triangle (a, b, c), Moller-Trumbore. True only when the segment crosses the
// inside of the triangle: 0 < t < 1 and strict barycentric bounds. eps is relative to the edge lengths.
bool segment_crosses(const Vec3& p, const Vec3& q, const Vec3& a, const Vec3& b, const Vec3& c) {
    const double eps = 1e-9;
    Vec3 d = sub(q, p);
    Vec3 e1 = sub(b, a);
    Vec3 e2 = sub(c, a);
    Vec3 h = cross(d, e2);
    double det = dot(e1, h);
    double scale = std::sqrt(dot(d, d) * dot(e1, e1) * dot(e2, e2));
    if (std::fabs(det) <= eps * scale) return false;  // parallel or coplanar: not counted
    double inv = 1.0 / det;
    Vec3 s = sub(p, a);
    double u = inv * dot(s, h);
    if (u <= eps || u >= 1.0 - eps) return false;
    Vec3 qv = cross(s, e1);
    double v = inv * dot(d, qv);
    if (v <= eps || u + v >= 1.0 - eps) return false;
    double t = inv * dot(e2, qv);
    return t > eps && t < 1.0 - eps;
}

// True when an edge of triangle x crosses the inside of triangle y.
bool edge_crosses(const Triangle& x, const Triangle& y) {
    for (int k = 0; k < 3; ++k)
        if (segment_crosses(x.v[k], x.v[(k + 1) % 3], y.v[0], y.v[1], y.v[2])) return true;
    return false;
}

}  // namespace

std::size_t count_self_intersections(const Mesh& mesh, double weld_tol, std::size_t max_tris, bool& skipped) {
    skipped = mesh.tris.size() > max_tris;
    if (skipped) return 0;
    Welder weld(weld_tol);
    std::vector<std::size_t> keep;                // index into mesh.tris
    std::vector<std::array<std::size_t, 3>> ids;  // welded vertex ids
    std::vector<Vec3> lo, hi;                     // bounding box of each kept triangle
    for (std::size_t i = 0; i < mesh.tris.size(); ++i) {
        const Triangle& t = mesh.tris[i];
        std::array<std::size_t, 3> f{weld(t.v[0]), weld(t.v[1]), weld(t.v[2])};
        if (degenerate(t, f)) continue;
        Vec3 l = t.v[0], u = t.v[0];
        for (const Vec3& p : t.v)
            for (int k = 0; k < 3; ++k) {
                l[k] = std::min(l[k], p[k]);
                u[k] = std::max(u[k], p[k]);
            }
        keep.push_back(i);
        ids.push_back(f);
        lo.push_back(l);
        hi.push_back(u);
    }
    std::size_t count = 0;
    for (std::size_t i = 0; i < keep.size(); ++i) {
        for (std::size_t j = i + 1; j < keep.size(); ++j) {
            bool apart = false;
            for (int k = 0; k < 3; ++k)
                if (hi[i][k] < lo[j][k] || hi[j][k] < lo[i][k]) apart = true;
            if (apart) continue;
            bool shared = false;
            for (int m = 0; m < 3; ++m)
                for (int n = 0; n < 3; ++n)
                    if (ids[i][m] == ids[j][n]) shared = true;
            if (shared) continue;
            const Triangle& x = mesh.tris[keep[i]];
            const Triangle& y = mesh.tris[keep[j]];
            if (edge_crosses(x, y) || edge_crosses(y, x)) ++count;  // count the pair once
        }
    }
    return count;
}

void self_intersect(const Mesh& mesh, double weld_tol, std::size_t max_tris, Printability& p) {
    p.has_self_intersect = true;
    p.self_intersect_cap = max_tris;
    p.self_intersections = count_self_intersections(mesh, weld_tol, max_tris, p.self_intersect_skipped);
}

// ---------- repair ----------

namespace {
struct Use {
    std::size_t face;
    bool forward;  // the face walks the edge from the lower to the higher vertex id
};
}  // namespace

Mesh repair(const Mesh& mesh, double weld_tol, RepairStats& st) {
    st = RepairStats{};
    Welder weld(weld_tol);
    std::set<std::array<std::size_t, 3>> seen;
    std::vector<Triangle> kept;
    std::vector<std::array<std::size_t, 3>> faces;
    for (const Triangle& t : mesh.tris) {
        std::array<std::size_t, 3> f{weld(t.v[0]), weld(t.v[1]), weld(t.v[2])};
        if (degenerate(t, f)) {
            ++st.removed_degenerate;
            continue;
        }
        std::array<std::size_t, 3> key = f;
        std::sort(key.begin(), key.end());
        if (!seen.insert(key).second) {
            ++st.removed_duplicate;
            continue;
        }
        kept.push_back(t);
        faces.push_back(f);
    }

    std::map<std::pair<std::size_t, std::size_t>, std::vector<Use>> edges;
    for (std::size_t fi = 0; fi < faces.size(); ++fi)
        for (int j = 0; j < 3; ++j) {
            std::size_t a = faces[fi][j], b = faces[fi][(j + 1) % 3];
            edges[{std::min(a, b), std::max(a, b)}].push_back({fi, a < b});
        }

    // Neighbors across 2-face edges; "same" means both faces walk the edge the same way.
    std::vector<std::vector<std::pair<std::size_t, bool>>> adj(faces.size());
    std::vector<char> on_bad_edge(faces.size(), 0);  // the face touches an open or non-manifold edge
    for (const auto& kv : edges) {
        const std::vector<Use>& u = kv.second;
        if (u.size() == 2) {
            bool same = u[0].forward == u[1].forward;
            adj[u[0].face].push_back({u[1].face, same});
            adj[u[1].face].push_back({u[0].face, same});
        } else {
            for (const Use& x : u) on_bad_edge[x.face] = 1;
        }
    }

    // Walk each patch. flag = 1 means the face is wound against the first face of its patch.
    std::vector<int> flag(faces.size(), -1);
    for (std::size_t s = 0; s < faces.size(); ++s) {
        if (flag[s] != -1) continue;
        flag[s] = 0;
        std::vector<std::size_t> patch{s};
        bool closed = true;
        for (std::size_t qi = 0; qi < patch.size(); ++qi) {
            std::size_t f = patch[qi];
            if (on_bad_edge[f]) closed = false;
            for (const auto& nb : adj[f]) {
                if (flag[nb.first] != -1) continue;
                flag[nb.first] = flag[f] ^ (nb.second ? 1 : 0);
                patch.push_back(nb.first);
            }
        }
        double vol0 = 0.0;  // patch volume with every face wound like the first face
        std::size_t count1 = 0;
        for (std::size_t f : patch) {
            vol0 += flag[f] ? -tet_volume(kept[f]) : tet_volume(kept[f]);
            count1 += static_cast<std::size_t>(flag[f]);
        }
        // Closed patch: point outward (positive volume). Open patch: flip the smaller group.
        int flip_group;
        if (closed && vol0 != 0.0) flip_group = vol0 > 0.0 ? 1 : 0;
        else flip_group = (2 * count1 > patch.size()) ? 0 : 1;
        for (std::size_t f : patch) {
            if (flag[f] != flip_group) continue;
            std::swap(kept[f].v[1], kept[f].v[2]);
            ++st.flipped;
        }
    }

    for (Triangle& t : kept) {
        Vec3 n = winding_normal(t);
        if (std::fabs(n[0] - t.normal[0]) > 1e-6 || std::fabs(n[1] - t.normal[1]) > 1e-6 ||
            std::fabs(n[2] - t.normal[2]) > 1e-6)
            ++st.normals_rewritten;
        t.normal = n;
    }
    Mesh out;
    out.tris = std::move(kept);
    out.format = mesh.format;
    return out;
}

// ---------- hole filling ----------

Mesh fill_holes(const Mesh& mesh, double weld_tol, std::size_t max_edges, std::size_t& filled) {
    filled = 0;
    Mesh out = mesh;
    Welder weld(weld_tol);
    std::vector<Vec3> pos;  // first position of each welded vertex
    std::set<std::array<std::size_t, 3>> seen;
    // Undirected edge -> each use as (from, to) in the direction of the kept face.
    std::map<std::pair<std::size_t, std::size_t>, std::vector<std::pair<std::size_t, std::size_t>>> uses;
    for (const Triangle& t : mesh.tris) {
        std::array<std::size_t, 3> f{};
        for (int j = 0; j < 3; ++j) {
            f[j] = weld(t.v[j]);
            if (f[j] == pos.size()) pos.push_back(t.v[j]);
        }
        if (degenerate(t, f)) continue;
        std::array<std::size_t, 3> key = f;
        std::sort(key.begin(), key.end());
        if (!seen.insert(key).second) continue;
        for (int j = 0; j < 3; ++j) {
            std::size_t a = f[j], b = f[(j + 1) % 3];
            uses[{std::min(a, b), std::max(a, b)}].push_back({a, b});
        }
    }

    // Open edges by start vertex, in the face direction.
    std::map<std::size_t, std::vector<std::size_t>> next;
    for (const auto& kv : uses)
        if (kv.second.size() == 1) next[kv.second[0].first].push_back(kv.second[0].second);

    std::set<std::pair<std::size_t, std::size_t>> used;  // open edges already walked
    for (const auto& kv : next) {
        const std::size_t start = kv.first;
        for (std::size_t first_to : kv.second) {
            if (!used.insert({start, first_to}).second) continue;
            std::vector<std::size_t> loop{start};
            bool ok = kv.second.size() == 1;
            std::size_t cur = first_to;
            while (ok && cur != start) {
                auto it = next.find(cur);
                if (it == next.end() || it->second.size() != 1) {
                    ok = false;  // the chain stops, or the vertex has two outgoing open edges
                    break;
                }
                std::size_t to = it->second[0];
                if (!used.insert({cur, to}).second) {
                    ok = false;  // the chain runs into an edge walked before
                    break;
                }
                loop.push_back(cur);
                cur = to;
            }
            if (!ok || loop.size() < 3 || loop.size() > max_edges) continue;

            Vec3 c{0.0, 0.0, 0.0};
            for (std::size_t id : loop)
                for (int ax = 0; ax < 3; ++ax) c[ax] += pos[id][ax];
            const double n = static_cast<double>(loop.size());
            for (int ax = 0; ax < 3; ++ax) c[ax] /= n;
            // The face walks loop[k] -> loop[k + 1]; the new triangle walks it back.
            for (std::size_t k = 0; k < loop.size(); ++k) {
                const Vec3& a = pos[loop[k]];
                const Vec3& b = pos[loop[(k + 1) % loop.size()]];
                out.tris.push_back(make_triangle(b, a, c));
            }
            ++filled;
        }
    }
    return out;
}

Mesh drop_bad_faces(const Mesh& mesh, double weld_tol) {
    Welder weld(weld_tol);
    std::set<std::array<std::size_t, 3>> seen;
    Mesh out;
    out.format = mesh.format;
    for (const Triangle& t : mesh.tris) {
        std::array<std::size_t, 3> f{weld(t.v[0]), weld(t.v[1]), weld(t.v[2])};
        if (degenerate(t, f)) continue;
        std::array<std::size_t, 3> key = f;
        std::sort(key.begin(), key.end());
        if (!seen.insert(key).second) continue;  // keep only the first copy, as analyze() does
        out.tris.push_back(t);
    }
    return out;
}

// ---------- units ----------

static bool unit_mm(const std::string& u, double& mm) {
    if (u == "mm") mm = 1.0;
    else if (u == "cm") mm = 10.0;
    else if (u == "m") mm = 1000.0;
    else if (u == "in") mm = 25.4;
    else if (u == "ft") mm = 304.8;
    else return false;
    return true;
}

bool unit_factor(const std::string& from, const std::string& to, double& factor) {
    double a = 0.0, b = 0.0;
    if (!unit_mm(from, a) || !unit_mm(to, b)) return false;
    factor = a / b;
    return true;
}

std::vector<SizeRow> size_table(const Report& r, const Vec3& build) {
    const char* units[5] = {"mm", "cm", "m", "in", "ft"};
    Vec3 size = sub(r.bbox_max, r.bbox_min);
    std::vector<SizeRow> rows;
    for (const char* u : units) {
        SizeRow row;
        row.unit = u;
        unit_factor(u, "mm", row.factor);
        for (int k = 0; k < 3; ++k) row.size_mm[k] = size[k] * row.factor;
        row.fits = row.size_mm[0] <= build[0] && row.size_mm[1] <= build[1] && row.size_mm[2] <= build[2];
        rows.push_back(row);
    }
    return rows;
}

// ---------- triangle quality ----------

Quality triangle_quality(const Mesh& mesh, double weld_tol, double sliver_deg) {
    Quality q;
    q.sliver_deg = sliver_deg;
    const double deg = 180.0 / std::acos(-1.0);
    Welder weld(weld_tol);
    for (const Triangle& t : mesh.tris) {
        std::array<std::size_t, 3> f{weld(t.v[0]), weld(t.v[1]), weld(t.v[2])};
        if (degenerate(t, f)) continue;
        // Side k is opposite corner k.
        double len[3];
        for (int k = 0; k < 3; ++k) {
            Vec3 e = sub(t.v[(k + 2) % 3], t.v[(k + 1) % 3]);
            len[k] = std::sqrt(dot(e, e));
        }
        double min_angle = 180.0;
        for (int k = 0; k < 3; ++k) {
            const double a = len[k], b = len[(k + 1) % 3], c = len[(k + 2) % 3];
            double cosv = (b * b + c * c - a * a) / (2.0 * b * c);  // law of cosines
            cosv = std::max(-1.0, std::min(1.0, cosv));
            min_angle = std::min(min_angle, std::acos(cosv) * deg);
        }
        double lo = std::min(len[0], std::min(len[1], len[2]));
        double hi = std::max(len[0], std::max(len[1], len[2]));
        if (q.measured == 0) {
            q.min_edge = lo;
            q.max_edge = hi;
            q.min_angle_deg = min_angle;
        } else {
            q.min_edge = std::min(q.min_edge, lo);
            q.max_edge = std::max(q.max_edge, hi);
            q.min_angle_deg = std::min(q.min_angle_deg, min_angle);
        }
        ++q.measured;
        if (min_angle < sliver_deg) ++q.slivers;
    }
    return q;
}

void scale_mesh(Mesh& mesh, double factor) {
    // A uniform positive scale keeps the normals.
    for (Triangle& t : mesh.tris)
        for (Vec3& p : t.v)
            for (double& x : p) x *= factor;
}

// ---------- SVG wireframe ----------

static std::string fx(double x) {
    std::ostringstream s;
    s << std::fixed << std::setprecision(2) << x;
    return s.str();
}

std::string to_svg(const Mesh& mesh, double weld_tol) {
    // Unique edges between welded vertices. Each vertex keeps its first position.
    Welder weld(weld_tol);
    std::vector<Vec3> pts;
    std::set<std::pair<std::size_t, std::size_t>> edges;
    for (const Triangle& t : mesh.tris) {
        std::size_t id[3];
        for (int j = 0; j < 3; ++j) {
            id[j] = weld(t.v[j]);
            if (id[j] == pts.size()) pts.push_back(t.v[j]);
        }
        for (int j = 0; j < 3; ++j) {
            std::size_t a = id[j], b = id[(j + 1) % 3];
            if (a != b) edges.insert({std::min(a, b), std::max(a, b)});
        }
    }
    Vec3 lo{}, hi{};
    if (!pts.empty()) lo = hi = pts[0];
    for (const Vec3& p : pts)
        for (int k = 0; k < 3; ++k) {
            lo[k] = std::min(lo[k], p[k]);
            hi[k] = std::max(hi[k], p[k]);
        }
    Vec3 size = sub(hi, lo);
    double ext = std::max(size[0], std::max(size[1], size[2]));
    double scale = ext > 0.0 ? 240.0 / ext : 1.0;  // the largest dimension is 240 px in every view

    struct View {
        const char* label;
        int u, v;  // world axis drawn left to right, world axis drawn bottom to top
    };
    const View views[3] = {{"front (X-Z)", 0, 2}, {"top (X-Y)", 0, 1}, {"right (Y-Z)", 1, 2}};
    const double pad = 20.0, label_h = 20.0;
    double width = pad, height = 0.0;
    double panel_w[3];
    for (int i = 0; i < 3; ++i) {
        panel_w[i] = std::max(size[views[i].u] * scale, 120.0);
        width += panel_w[i] + pad;
        height = std::max(height, size[views[i].v] * scale);
    }
    height += 2.0 * pad + label_h;

    std::ostringstream o;
    o << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" << fx(width) << "\" height=\"" << fx(height)
      << "\" viewBox=\"0 0 " << fx(width) << ' ' << fx(height) << "\">\n"
      << "<rect width=\"100%\" height=\"100%\" fill=\"white\"/>\n";
    double x0 = pad;
    const double top = pad + label_h;
    for (int i = 0; i < 3; ++i) {
        const View& w = views[i];
        o << "<text x=\"" << fx(x0) << "\" y=\"" << fx(pad + 12.0)
          << "\" font-family=\"monospace\" font-size=\"12\">" << w.label << "</text>\n";
        o << "<path fill=\"none\" stroke=\"#222\" stroke-width=\"1\" d=\"";
        for (const auto& e : edges) {
            const Vec3& a = pts[e.first];
            const Vec3& b = pts[e.second];
            o << 'M' << fx(x0 + (a[w.u] - lo[w.u]) * scale) << ' ' << fx(top + (hi[w.v] - a[w.v]) * scale) << 'L'
              << fx(x0 + (b[w.u] - lo[w.u]) * scale) << ' ' << fx(top + (hi[w.v] - b[w.v]) * scale);
        }
        o << "\"/>\n";
        x0 += panel_w[i] + pad;
    }
    o << "</svg>\n";
    return o.str();
}

}  // namespace stli
