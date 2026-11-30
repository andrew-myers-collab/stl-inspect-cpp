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
static bool obj_index(const std::string& tok, std::size_t nverts, std::size_t& out) {
    std::string head = tok.substr(0, tok.find('/'));
    if (head.empty()) return false;
    char* end = nullptr;
    long long i = std::strtoll(head.c_str(), &end, 10);
    if (*end != '\0' || i == 0) return false;
    long long n = static_cast<long long>(nverts);
    long long idx = i > 0 ? i - 1 : n + i;  // a negative index counts back from the last vertex
    if (idx < 0 || idx >= n) return false;
    out = static_cast<std::size_t>(idx);
    return true;
}

bool parse_obj(const std::string& data, Mesh& mesh, std::string& err) {
    mesh.tris.clear();
    std::vector<Vec3> verts;
    std::istringstream in(data);
    std::string line;
    std::size_t lineno = 0;
    while (std::getline(in, line)) {
        ++lineno;
        std::size_t hash = line.find('#');
        if (hash != std::string::npos) line.erase(hash);
        std::istringstream ls(line);
        std::string key;
        if (!(ls >> key)) continue;
        std::string where = "line " + std::to_string(lineno);
        if (key == "v") {
            Vec3 p{};
            if (!(ls >> p[0] >> p[1] >> p[2]) || !finite_vec(p)) {
                err = where + ": bad 'v' line";
                return false;
            }
            verts.push_back(p);
        } else if (key == "f") {
            std::vector<std::size_t> idx;
            std::string tok;
            while (ls >> tok) {
                std::size_t i = 0;
                if (!obj_index(tok, verts.size(), i)) {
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
        // vt, vn, o, g, s, usemtl, mtllib and other lines need no action.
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
