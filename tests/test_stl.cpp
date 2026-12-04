// Plain test executable. Returns nonzero when any check fails. CTest runs it.
#include "stl.h"

#include <cmath>
#include <iostream>
#include <string>

#ifndef SAMPLES_DIR
#define SAMPLES_DIR "samples"
#endif

static int g_pass = 0;
static int g_fail = 0;

#define CHECK(cond)                                                                    \
    do {                                                                               \
        if (cond) {                                                                    \
            ++g_pass;                                                                  \
        } else {                                                                       \
            ++g_fail;                                                                  \
            std::cerr << __FILE__ << ":" << __LINE__ << ": CHECK failed: " #cond "\n"; \
        }                                                                              \
    } while (0)

static bool approx(double a, double b) { return std::fabs(a - b) <= 1e-6 * (1.0 + std::fabs(b)); }

using stli::Mesh;
using stli::Report;
using stli::Vec3;

static void test_cube() {
    Report r = stli::analyze(stli::make_cube(10.0));
    CHECK(r.triangles == 12);
    CHECK(r.unique_vertices == 8);
    CHECK(r.edges == 18);
    CHECK(approx(r.surface_area, 600.0));
    CHECK(approx(r.signed_volume, 1000.0));
    CHECK(approx(r.bbox_min[0], 0.0) && approx(r.bbox_max[2], 10.0));
    CHECK(r.degenerate == 0 && r.duplicate == 0);
    CHECK(r.open_edges == 0 && r.nonmanifold_edges == 0);
    CHECK(r.watertight);
    CHECK(r.orientation_conflicts == 0 && r.inverted_faces == 0 && !r.inside_out);
    CHECK(r.normal_mismatch == 0);
    CHECK(r.pass());
}

static void test_cube_with_hole() {
    Report r = stli::analyze(stli::make_cube_with_hole(10.0));
    CHECK(r.triangles == 10);
    CHECK(r.edges == 17);
    CHECK(approx(r.surface_area, 500.0));
    CHECK(r.open_edges == 4);
    CHECK(r.nonmanifold_edges == 0);
    CHECK(!r.watertight);
    CHECK(r.inverted_faces == 0);
    CHECK(!r.pass());
}

static void test_flipped_face() {
    Report r = stli::analyze(stli::make_flipped_face(10.0));
    CHECK(r.watertight);
    CHECK(r.orientation_conflicts == 4);
    CHECK(r.inverted_faces == 2);
    CHECK(!r.inside_out);
    CHECK(approx(r.signed_volume, 1000.0 / 3.0));
    CHECK(r.normal_mismatch == 0);  // stored normals follow the (wrong) winding
    CHECK(!r.pass());
}

static void test_inside_out() {
    Mesh m = stli::make_cube(10.0);
    for (stli::Triangle& t : m.tris) t = stli::make_triangle(t.v[0], t.v[2], t.v[1]);
    Report r = stli::analyze(m);
    CHECK(r.watertight);
    CHECK(r.orientation_conflicts == 0);
    CHECK(approx(r.signed_volume, -1000.0));
    CHECK(r.inside_out);
    CHECK(r.inverted_faces == 12);
    CHECK(!r.pass());
}

static void test_degenerate() {
    Mesh m = stli::make_cube(10.0);
    m.tris.push_back(stli::make_triangle({0, 0, 0}, {5, 0, 0}, {10, 0, 0}));  // collinear
    m.tris.push_back(stli::make_triangle({1, 1, 1}, {1, 1, 1}, {2, 2, 2}));   // repeated vertex
    Report r = stli::analyze(m);
    CHECK(r.degenerate == 2);
    CHECK(r.open_edges == 0);  // degenerate faces stay out of the edge checks
    CHECK(r.watertight);
    CHECK(!r.pass());
}

static void test_duplicate() {
    Mesh m = stli::make_cube(10.0);
    const stli::Triangle t = m.tris[0];
    m.tris.push_back(t);                                         // exact copy
    m.tris.push_back(stli::make_triangle(t.v[1], t.v[2], t.v[0]));  // same face, rotated start
    Report r = stli::analyze(m);
    CHECK(r.duplicate == 2);
    CHECK(r.nonmanifold_edges == 0);
    CHECK(r.watertight);
    CHECK(approx(r.surface_area, 700.0));
    CHECK(!r.pass());
}

static void test_nonmanifold() {
    Mesh m = stli::make_cube(10.0);
    m.tris.push_back(stli::make_triangle({0, 0, 0}, {10, 0, 0}, {5, -10, 0}));  // fin on a cube edge
    Report r = stli::analyze(m);
    CHECK(r.nonmanifold_edges == 1);
    CHECK(r.open_edges == 2);
    CHECK(!r.watertight);
    CHECK(!r.pass());
}

static void test_normal_mismatch() {
    Mesh m = stli::make_cube(10.0);
    Vec3 n = m.tris[0].normal;
    m.tris[0].normal = {-n[0], -n[1], -n[2]};
    Report r = stli::analyze(m);
    CHECK(r.normal_mismatch == 1);
    CHECK(r.inverted_faces == 0);  // winding is still correct
    CHECK(!r.pass());
}

static void test_weld_tolerance() {
    Mesh m = stli::make_cube(10.0);
    m.tris[0].v[0][0] += 1e-9;
    CHECK(stli::analyze(m, 1e-6).watertight);
    Report fine = stli::analyze(m, 1e-12);
    CHECK(fine.open_edges > 0);
    CHECK(!fine.watertight);
}

static void test_binary_round_trip() {
    Mesh m = stli::make_flipped_face(10.0);
    std::string bin = stli::to_binary_stl(m);
    CHECK(bin.size() == 84u + 50u * 12u);
    Mesh back;
    std::string err;
    CHECK(stli::parse_stl(bin, back, err));
    CHECK(back.format == "binary");
    CHECK(back.tris.size() == 12);
    Report r = stli::analyze(back);
    CHECK(r.inverted_faces == 2 && r.watertight);
}

static void test_binary_header_starts_with_solid() {
    std::string bin = stli::to_binary_stl(stli::make_cube(1.0));
    bin.replace(0, 5, "solid");
    Mesh back;
    std::string err;
    CHECK(stli::parse_stl(bin, back, err));
    CHECK(back.format == "binary");
    CHECK(back.tris.size() == 12);
}

static void test_ascii_round_trip() {
    std::string text = stli::to_ascii_stl(stli::make_cube_with_hole(2.5), "demo");
    Mesh back;
    std::string err;
    CHECK(stli::parse_stl(text, back, err));
    CHECK(back.format == "ascii");
    CHECK(back.tris.size() == 10);
    Report r = stli::analyze(back);
    CHECK(r.open_edges == 4);
    CHECK(approx(r.bbox_max[1], 2.5));
}

static void test_ascii_uppercase_keywords() {
    std::string text =
        "SOLID upper\nFACET NORMAL 0 0 1\nOUTER LOOP\nVERTEX 0 0 0\nVERTEX 1 0 0\nVERTEX 0 1 0\n"
        "ENDLOOP\nENDFACET\nENDSOLID upper\n";
    Mesh back;
    std::string err;
    CHECK(stli::parse_stl(text, back, err));
    CHECK(back.tris.size() == 1);
}

static void test_bad_input() {
    Mesh m;
    std::string err;
    CHECK(!stli::parse_stl("hello world", m, err));
    CHECK(!err.empty());

    std::string bin = stli::to_binary_stl(stli::make_cube(1.0));
    bin.resize(bin.size() - 7);  // truncated, and header does not start with "solid"
    CHECK(!stli::parse_stl(bin, m, err));

    std::string two = "solid x\nfacet normal 0 0 1\nouter loop\nvertex 0 0 0\nvertex 1 0 0\nendloop\nendfacet\n";
    CHECK(!stli::parse_stl(two, m, err));

    std::string open = "solid x\nfacet normal 0 0 1\nouter loop\nvertex 0 0 0\n";
    CHECK(!stli::parse_stl(open, m, err));

    CHECK(!stli::read_stl("this/file/does/not/exist.stl", m, err));
}

static void test_empty_mesh() {
    Mesh m;
    Report r = stli::analyze(m);
    CHECK(r.triangles == 0);
    CHECK(!r.pass());
    std::string bin = stli::to_binary_stl(m);
    CHECK(bin.size() == 84u);
    std::string err;
    CHECK(stli::parse_stl(bin, m, err));
    CHECK(m.tris.empty() && m.format == "binary");
}

static void test_json() {
    Report r = stli::analyze(stli::make_cube_with_hole(10.0));
    std::string j = stli::format_json(r, "C:\\models\\say \"hi\".stl", "binary");
    CHECK(j.find("\"file\": \"C:\\\\models\\\\say \\\"hi\\\".stl\"") != std::string::npos);
    CHECK(j.find("\"open_edges\": 4") != std::string::npos);
    CHECK(j.find("\"pass\": false") != std::string::npos);
    CHECK(j.find("\"defects\": [\"open edges\"]") != std::string::npos);
    CHECK(j.front() == '{' && j.back() == '}');
    CHECK(stli::json_escape(std::string("a\tb\x01")) == "a\\tb\\u0001");
}

static void test_text() {
    std::string t = stli::format_text(stli::analyze(stli::make_cube(10.0)), "cube.stl", "memory");
    CHECK(t.find("Watertight:            yes") != std::string::npos);
    CHECK(t.find("Result:                PASS") != std::string::npos);
    CHECK(t.find("Size:                  10 x 10 x 10") != std::string::npos);
}

static Report read_sample(const std::string& name, bool& ok) {
    Mesh m;
    std::string err;
    ok = stli::read_stl(std::string(SAMPLES_DIR) + "/" + name, m, err);
    if (!ok) std::cerr << "cannot read sample " << name << ": " << err << "\n";
    return stli::analyze(m);
}

static void test_samples() {
    bool ok = false;
    Report cube = read_sample("cube.stl", ok);
    CHECK(ok && cube.pass() && approx(cube.signed_volume, 1000.0));

    Report hole = read_sample("cube_hole.stl", ok);
    CHECK(ok && hole.open_edges == 4 && !hole.pass());

    Report flip = read_sample("flipped_face.stl", ok);
    CHECK(ok && flip.inverted_faces == 2 && flip.orientation_conflicts == 4);

    Report mixed = read_sample("mixed_defects.stl", ok);
    CHECK(ok && mixed.triangles == 15);
    CHECK(mixed.degenerate == 1 && mixed.duplicate == 1);
    CHECK(mixed.open_edges == 2 && mixed.nonmanifold_edges == 1);
    CHECK(mixed.unique_vertices == 10 && mixed.edges == 20);
    CHECK(approx(mixed.surface_area, 700.0));
    CHECK(mixed.shells == 1);  // the fin joins the cube on a shared edge
}

// ---------- feature round: shells, properties, printability, repair, units, SVG, OBJ ----------

static Mesh reversed(Mesh m) {
    for (stli::Triangle& t : m.tris) t = stli::make_triangle(t.v[0], t.v[2], t.v[1]);
    return m;
}

static Mesh read_or_empty(const std::string& name) {
    Mesh m;
    std::string err;
    if (!stli::read_mesh(std::string(SAMPLES_DIR) + "/" + name, m, err))
        std::cerr << "cannot read sample " << name << ": " << err << "\n";
    return m;
}

// Box of size sx x sy x sz, turned 30 deg about z, then 20 deg about x, then moved by (5, -3, 7).
static Mesh rotated_box(double sx, double sy, double sz) {
    const double pi = std::acos(-1.0);
    const double a = 30.0 * pi / 180.0, b = 20.0 * pi / 180.0;
    Mesh m = stli::make_cube(1.0);
    for (stli::Triangle& t : m.tris) {
        for (Vec3& p : t.v) {
            Vec3 q{p[0] * sx, p[1] * sy, p[2] * sz};
            Vec3 r{q[0] * std::cos(a) - q[1] * std::sin(a), q[0] * std::sin(a) + q[1] * std::cos(a), q[2]};
            p = {r[0] + 5.0, r[1] * std::cos(b) - r[2] * std::sin(b) - 3.0, r[1] * std::sin(b) + r[2] * std::cos(b) + 7.0};
        }
        t = stli::make_triangle(t.v[0], t.v[1], t.v[2]);
    }
    return m;
}

static void test_shells() {
    CHECK(stli::analyze(stli::make_cube(10.0)).shells == 1);
    CHECK(stli::analyze(stli::make_cube_with_hole(10.0)).shells == 1);
    CHECK(stli::analyze(stli::make_two_cubes(10.0)).shells == 2);
    CHECK(stli::analyze(Mesh{}).shells == 0);
    Mesh m = stli::make_two_cubes(10.0);
    m.tris.push_back(stli::make_triangle({50, 50, 50}, {51, 50, 50}, {50, 51, 50}));  // loose triangle
    CHECK(stli::analyze(m).shells == 3);
}

static void test_props_two_cubes() {
    Mesh m = stli::make_two_cubes(10.0);
    Report r = stli::analyze(m);
    CHECK(r.watertight && r.pass());
    CHECK(approx(r.signed_volume, 2000.0));
    stli::Props p = stli::properties(m, r);
    CHECK(p.shells == 2);
    CHECK(p.com_basis == "volume");
    CHECK(approx(p.center_of_mass[0], 15.0) && approx(p.center_of_mass[1], 5.0) && approx(p.center_of_mass[2], 15.0));
    // The cubes sit on a 45 deg diagonal in X-Z, so the principal box is turned 45 deg about y.
    const double s2 = std::sqrt(2.0);
    CHECK(approx(p.principal_dims[0], 60.0 / s2));
    CHECK(approx(p.principal_dims[1], 20.0 / s2));
    CHECK(approx(p.principal_dims[2], 10.0));
}

static void test_props_cube_and_open() {
    Mesh cube = stli::make_cube(10.0);
    stli::Props p = stli::properties(cube, stli::analyze(cube));
    CHECK(p.com_basis == "volume");
    CHECK(approx(p.center_of_mass[0], 5.0) && approx(p.center_of_mass[2], 5.0));
    CHECK(approx(p.principal_dims[0], 10.0) && approx(p.principal_dims[1], 10.0) && approx(p.principal_dims[2], 10.0));

    // Open mesh: the center comes from the 5 remaining faces.
    Mesh hole = stli::make_cube_with_hole(10.0);
    stli::Props h = stli::properties(hole, stli::analyze(hole));
    CHECK(h.com_basis == "surface");
    CHECK(approx(h.center_of_mass[0], 5.0) && approx(h.center_of_mass[1], 5.0) && approx(h.center_of_mass[2], 4.0));

    // Inside-out cube: the volume is negative but the center is the same.
    Mesh inv = reversed(cube);
    stli::Props q = stli::properties(inv, stli::analyze(inv));
    CHECK(q.com_basis == "volume" && approx(q.center_of_mass[1], 5.0));

    stli::Props e = stli::properties(Mesh{}, stli::analyze(Mesh{}));
    CHECK(e.com_basis == "none" && e.shells == 0);
}

static void test_principal_rotated_box() {
    Mesh m = rotated_box(20.0, 10.0, 4.0);
    Report r = stli::analyze(m);
    CHECK(r.watertight && approx(r.signed_volume, 800.0));
    stli::Props p = stli::properties(m, r);
    CHECK(approx(p.principal_dims[0], 20.0));
    CHECK(approx(p.principal_dims[1], 10.0));
    CHECK(approx(p.principal_dims[2], 4.0));
    // Box center (10, 5, 2) after the same turn and move.
    const double pi = std::acos(-1.0);
    const double a = 30.0 * pi / 180.0, b = 20.0 * pi / 180.0;
    double x = 10.0 * std::cos(a) - 5.0 * std::sin(a), y = 10.0 * std::sin(a) + 5.0 * std::cos(a);
    CHECK(approx(p.center_of_mass[0], x + 5.0));
    CHECK(approx(p.center_of_mass[1], y * std::cos(b) - 2.0 * std::sin(b) - 3.0));
    CHECK(approx(p.center_of_mass[2], y * std::sin(b) + 2.0 * std::cos(b) + 7.0));
    // The longest axis is the box x axis turned 30 deg about z, then 20 deg about x.
    Vec3 ax{std::cos(a), std::sin(a) * std::cos(b), std::sin(a) * std::sin(b)};
    CHECK(approx(std::fabs(stli::dot(p.principal_axes[0], ax)), 1.0));
    // The world box is larger than the principal box.
    CHECK((r.bbox_max[0] - r.bbox_min[0]) > 20.0);
}

static void test_overhang() {
    stli::Printability p;
    stli::overhang(stli::make_cube(10.0), 45.0, p);
    CHECK(p.has_overhang && p.overhang_faces == 0 && approx(p.overhang_area, 0.0));  // bottom is on the bed

    stli::overhang(stli::make_two_cubes(10.0), 45.0, p);
    CHECK(p.overhang_faces == 2 && approx(p.overhang_area, 100.0));  // bottom of the floating cube

    stli::overhang(stli::make_two_cubes(10.0), 90.0, p);
    CHECK(p.overhang_faces == 0);

    // One face with unit normal (0.8, 0, -0.6): 53.13 deg from vertical, area 2.5.
    Mesh slope;
    slope.tris.push_back(stli::make_triangle({0, 0, 5}, {0, 1, 5}, {3, 0, 9}));
    CHECK(approx(slope.tris[0].normal[0], 0.8) && approx(slope.tris[0].normal[2], -0.6));
    stli::overhang(slope, 45.0, p);
    CHECK(p.overhang_faces == 0);
    stli::overhang(slope, 30.0, p);
    CHECK(p.overhang_faces == 1 && approx(p.overhang_area, 2.5));

    stli::overhang(Mesh{}, 45.0, p);
    CHECK(p.overhang_faces == 0);
}

static void test_build_fit() {
    Report cube = stli::analyze(stli::make_cube(10.0));
    stli::Printability p;
    stli::build_fit(cube, {10.0, 10.0, 10.0}, p);
    CHECK(p.has_build && p.fits && p.fits_rotated);
    CHECK(!stli::extra_defect(&p));
    stli::build_fit(cube, {9.0, 20.0, 20.0}, p);
    CHECK(!p.fits && !p.fits_rotated);
    CHECK(stli::extra_defect(&p));

    Mesh slab = stli::make_cube(1.0);
    for (stli::Triangle& t : slab.tris)
        for (Vec3& v : t.v) v = {v[0] * 20.0, v[1] * 10.0, v[2] * 4.0};
    stli::build_fit(stli::analyze(slab), {5.0, 25.0, 15.0}, p);
    CHECK(!p.fits && p.fits_rotated);
    CHECK(!stli::extra_defect(nullptr));
}

static void test_extra_output() {
    Mesh m = stli::make_two_cubes(10.0);
    Report r = stli::analyze(m);
    // No extras: the same text and JSON as before this round.
    CHECK(stli::format_text(r, "a.stl", "binary") == stli::format_text(r, "a.stl", "binary", nullptr, nullptr));
    CHECK(stli::format_json(r, "a.stl", "binary") == stli::format_json(r, "a.stl", "binary", nullptr, nullptr));
    CHECK(stli::format_text(r, "a.stl", "binary").find("Shells") == std::string::npos);

    stli::Props p = stli::properties(m, r);
    stli::Printability pt;
    stli::overhang(m, 45.0, pt);
    stli::build_fit(r, {25.0, 25.0, 25.0}, pt);
    std::string t = stli::format_text(r, "a.stl", "binary", &p, &pt);
    CHECK(t.find("  Shells:                2\n") != std::string::npos);
    CHECK(t.find("  Center of mass:        15 5 15 (volume)\n") != std::string::npos);
    CHECK(t.find("  Overhang area:         100 (2 faces past 45 deg)\n") != std::string::npos);
    CHECK(t.find("  Build volume:          25 x 25 x 25: does not fit\n") != std::string::npos);
    CHECK(t.find("Result:                FAIL (exceeds build volume)") != std::string::npos);

    std::string j = stli::format_json(r, "a.stl", "binary", &p, &pt);
    CHECK(j.find("\"shells\": 2, ") != std::string::npos);
    CHECK(j.find("\"center_of_mass\": [15, 5, 15], \"center_of_mass_basis\": \"volume\"") != std::string::npos);
    CHECK(j.find("\"overhang_area\": 100, \"overhang_faces\": 2") != std::string::npos);
    CHECK(j.find("\"fits_build_volume\": false, \"fits_build_volume_rotated\": false") != std::string::npos);
    CHECK(j.find("\"defects\": [\"exceeds build volume\"]") != std::string::npos);
    CHECK(j.front() == '{' && j.back() == '}');
}

static void test_repair_flipped_face() {
    stli::RepairStats st;
    Mesh fixed = stli::repair(stli::make_flipped_face(10.0), 1e-6, st);
    CHECK(st.removed_degenerate == 0 && st.removed_duplicate == 0);
    CHECK(st.flipped == 2);
    CHECK(st.normals_rewritten == 2);
    Report r = stli::analyze(fixed);
    CHECK(fixed.tris.size() == 12);
    CHECK(r.pass() && approx(r.signed_volume, 1000.0));
}

static void test_repair_inside_out_per_shell() {
    stli::RepairStats st;
    Mesh fixed = stli::repair(reversed(stli::make_cube(10.0)), 1e-6, st);
    CHECK(st.flipped == 12);
    CHECK(stli::analyze(fixed).pass());

    // Only the second cube is inside out. Each shell is turned outward on its own.
    Mesh m = stli::make_cube(10.0);
    Mesh top = reversed(stli::make_two_cubes(10.0));
    m.tris.insert(m.tris.end(), top.tris.begin() + 12, top.tris.end());
    Report before = stli::analyze(m);
    CHECK(before.shells == 2 && approx(before.signed_volume, 0.0));
    fixed = stli::repair(m, 1e-6, st);
    CHECK(st.flipped == 12);
    Report after = stli::analyze(fixed);
    CHECK(after.pass() && approx(after.signed_volume, 2000.0));
}

static void test_repair_removes_bad_faces() {
    Mesh m = stli::make_cube(10.0);
    m.tris.push_back(stli::make_triangle({0, 0, 0}, {5, 0, 0}, {10, 0, 0}));  // collinear
    m.tris.push_back(stli::make_triangle({1, 1, 1}, {1, 1, 1}, {2, 2, 2}));   // repeated vertex
    m.tris.push_back(m.tris[0]);
    m.tris.push_back(stli::make_triangle(m.tris[0].v[1], m.tris[0].v[2], m.tris[0].v[0]));
    Vec3 n = m.tris[5].normal;
    m.tris[5].normal = {-n[0], -n[1], -n[2]};  // wrong stored normal
    stli::RepairStats st;
    Mesh fixed = stli::repair(m, 1e-6, st);
    CHECK(st.removed_degenerate == 2);
    CHECK(st.removed_duplicate == 2);
    CHECK(st.flipped == 0);
    CHECK(st.normals_rewritten == 1);
    CHECK(fixed.tris.size() == 12);
    CHECK(stli::analyze(fixed).pass());
}

static void test_repair_open_patch_majority() {
    Mesh m = stli::make_cube_with_hole(10.0);
    m.tris[0] = stli::make_triangle(m.tris[0].v[0], m.tris[0].v[2], m.tris[0].v[1]);
    CHECK(stli::analyze(m).orientation_conflicts == 3);
    stli::RepairStats st;
    Mesh fixed = stli::repair(m, 1e-6, st);
    CHECK(st.flipped == 1);
    Report r = stli::analyze(fixed);
    CHECK(r.orientation_conflicts == 0 && r.inverted_faces == 0);
    CHECK(r.open_edges == 4);  // repair does not fill holes
}

static void test_repair_sample() {
    stli::RepairStats st;
    Mesh fixed = stli::repair(read_or_empty("mixed_defects.stl"), 1e-6, st);
    CHECK(st.removed_degenerate == 1 && st.removed_duplicate == 1);
    CHECK(st.flipped == 0 && st.normals_rewritten == 0);
    Report r = stli::analyze(fixed);
    CHECK(fixed.tris.size() == 13);
    CHECK(r.degenerate == 0 && r.duplicate == 0);
    CHECK(r.nonmanifold_edges == 1 && !r.pass());  // the fin stays: repair does not cut geometry
}

static void test_units_and_convert() {
    double f = 0.0;
    CHECK(stli::unit_factor("in", "mm", f) && approx(f, 25.4));
    CHECK(stli::unit_factor("mm", "in", f) && approx(f, 1.0 / 25.4));
    CHECK(stli::unit_factor("m", "cm", f) && approx(f, 100.0));
    CHECK(stli::unit_factor("ft", "in", f) && approx(f, 12.0));
    CHECK(!stli::unit_factor("in", "furlong", f));
    CHECK(!stli::unit_factor("", "mm", f));

    Mesh m = read_or_empty("cube.stl");
    CHECK(m.format == "ascii");
    stli::unit_factor("in", "mm", f);
    stli::scale_mesh(m, f);
    Mesh bin;
    std::string err;
    CHECK(stli::parse_stl(stli::to_binary_stl(m), bin, err));
    CHECK(bin.format == "binary");
    Report r = stli::analyze(bin);
    CHECK(approx(r.bbox_max[0], 254.0) && approx(r.bbox_max[2], 254.0));
    CHECK(approx(r.signed_volume, 254.0 * 254.0 * 254.0));
    CHECK(r.pass());

    Mesh txt;
    CHECK(stli::parse_stl(stli::to_ascii_stl(bin, "converted"), txt, err));
    CHECK(txt.format == "ascii" && txt.tris.size() == 12);
    CHECK(approx(stli::analyze(txt).bbox_max[1], 254.0));
}

static std::size_t count_char(const std::string& s, char c) {
    std::size_t n = 0;
    for (char x : s) n += (x == c) ? 1 : 0;
    return n;
}

static void test_svg() {
    std::string s = stli::to_svg(stli::make_cube(10.0));
    CHECK(s.rfind("<svg xmlns=\"http://www.w3.org/2000/svg\"", 0) == 0);
    CHECK(s.size() > 7 && s.substr(s.size() - 7) == "</svg>\n");
    CHECK(s.find("width=\"800.00\" height=\"300.00\"") != std::string::npos);
    CHECK(s.find(">front (X-Z)<") != std::string::npos);
    CHECK(s.find(">top (X-Y)<") != std::string::npos);
    CHECK(s.find(">right (Y-Z)<") != std::string::npos);
    CHECK(count_char(s, 'M') == 3 * 18);  // 18 unique edges in each of 3 views
    CHECK(count_char(s, 'L') == 3 * 18);
    // The front view puts the bottom-left cube corner at the bottom-left of the first panel.
    CHECK(s.find("M20.00 280.00L") != std::string::npos);

    std::string p = stli::to_svg(read_or_empty("pyramid.obj"));
    CHECK(count_char(p, 'M') == 3 * 9);

    std::string e = stli::to_svg(Mesh{});
    CHECK(count_char(e, 'M') == 0 && e.substr(e.size() - 7) == "</svg>\n");
}

static void test_obj() {
    Mesh m = read_or_empty("pyramid.obj");
    CHECK(m.format == "obj");
    CHECK(m.tris.size() == 6);  // the quad base becomes 2 triangles
    Report r = stli::analyze(m);
    CHECK(r.unique_vertices == 5 && r.edges == 9);
    CHECK(r.pass());
    CHECK(approx(r.signed_volume, 200.0));
    CHECK(approx(r.surface_area, 100.0 + 20.0 * std::sqrt(61.0)));
    stli::Props p = stli::properties(m, r);
    CHECK(approx(p.center_of_mass[0], 5.0) && approx(p.center_of_mass[1], 5.0) && approx(p.center_of_mass[2], 1.5));
    CHECK(approx(p.principal_dims[0], 10.0) && approx(p.principal_dims[1], 10.0) && approx(p.principal_dims[2], 6.0));

    std::string err;
    Mesh q;
    CHECK(stli::parse_obj("# comment\r\nv 0 0 0\r\nv 1 0 0\r\nv 1 1 0\r\nv 0 1 0 # corner\r\nf -4 -3 -2 -1\r\n", q, err));
    CHECK(q.tris.size() == 2 && approx(q.tris[0].normal[2], 1.0));

    CHECK(!stli::parse_obj("v 0 0 0\nv 1 0 0\nf 1 2\n", q, err));
    CHECK(err.find("line 3") != std::string::npos);
    CHECK(!stli::parse_obj("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 4\n", q, err));
    CHECK(!stli::parse_obj("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 0 1 2\n", q, err));
    CHECK(!stli::parse_obj("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 -4\n", q, err));
    CHECK(!stli::parse_obj("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 x\n", q, err));
    CHECK(!stli::parse_obj("v 0 zero 0\n", q, err));

    // read_mesh keeps STL files on the STL reader.
    Mesh s = read_or_empty("cube.stl");
    CHECK(s.format == "ascii" && s.tris.size() == 12);
    CHECK(!stli::read_mesh("this/file/does/not/exist.obj", q, err));
}

// ---------- round 1: self-intersection, hole filling, clean properties, OBJ reader ----------

static Mesh moved(Mesh m, double dx, double dy, double dz) {
    for (stli::Triangle& t : m.tris)
        for (Vec3& p : t.v) p = {p[0] + dx, p[1] + dy, p[2] + dz};
    return m;
}

static Mesh joined(Mesh a, const Mesh& b) {
    a.tris.insert(a.tris.end(), b.tris.begin(), b.tris.end());
    return a;
}

// Two closed cubes; the second is moved by (4, 3, 5), so the shells cross.
static Mesh overlapping_cubes() { return joined(stli::make_cube(10.0), moved(stli::make_cube(10.0), 4.0, 3.0, 5.0)); }

static void test_self_intersections() {
    bool skipped = true;
    CHECK(stli::count_self_intersections(stli::make_cube(10.0), 1e-6, 5000, skipped) == 0);
    CHECK(!skipped);
    CHECK(stli::count_self_intersections(stli::make_two_cubes(10.0), 1e-6, 5000, skipped) == 0);

    Mesh ov = overlapping_cubes();
    CHECK(stli::analyze(ov).pass());  // each cube is clean on its own
    CHECK(stli::count_self_intersections(ov, 1e-6, 5000, skipped) >= 1);
    CHECK(!skipped);

    // Cap: more than max_tris triangles skips the check; exactly max_tris does not.
    CHECK(stli::count_self_intersections(ov, 1e-6, 23, skipped) == 0);
    CHECK(skipped);
    CHECK(stli::count_self_intersections(ov, 1e-6, 24, skipped) >= 1);
    CHECK(!skipped);

    // Coplanar touching is not counted: the second cube touches the x = 10 face and shares the z = 0 plane.
    Mesh touch = joined(stli::make_cube(10.0), moved(stli::make_cube(10.0), 10.0, 3.0, 0.0));
    CHECK(stli::count_self_intersections(touch, 1e-6, 5000, skipped) == 0);

    // Duplicate faces share all vertices, and degenerate faces are left out.
    Mesh dup = stli::make_cube(10.0);
    dup.tris.push_back(dup.tris[0]);
    dup.tris.push_back(stli::make_triangle({2, 2, -5}, {2, 2, 5}, {2, 2, 15}));  // collinear, crosses the bottom
    CHECK(stli::count_self_intersections(dup, 1e-6, 5000, skipped) == 0);

    // The OBJ sample has the same two cubes.
    Mesh obj = read_or_empty("overlap_cubes.obj");
    CHECK(obj.tris.size() == 24 && stli::analyze(obj).pass());
    CHECK(stli::count_self_intersections(obj, 1e-6, 5000, skipped) >= 1);
}

static void test_self_intersect_output() {
    Mesh ov = overlapping_cubes();
    Report r = stli::analyze(ov);
    stli::Printability p;
    stli::self_intersect(ov, 1e-6, 5000, p);
    CHECK(p.has_self_intersect && !p.self_intersect_skipped && p.self_intersections >= 1);
    CHECK(stli::extra_defect(&p));
    const std::string k = std::to_string(p.self_intersections);
    std::string t = stli::format_text(r, "ov.stl", "memory", nullptr, &p);
    CHECK(t.find("  Self-intersections:    " + k + "\n") != std::string::npos);
    CHECK(t.find("Result:                FAIL (self-intersections)") != std::string::npos);
    std::string j = stli::format_json(r, "ov.stl", "memory", nullptr, &p);
    CHECK(j.find("\"self_intersections\": " + k + ", ") != std::string::npos);
    CHECK(j.find("\"defects\": [\"self-intersections\"]") != std::string::npos);

    stli::Printability q;
    stli::self_intersect(ov, 1e-6, 10, q);
    CHECK(q.self_intersect_skipped && q.self_intersections == 0);
    CHECK(!stli::extra_defect(&q));
    t = stli::format_text(r, "ov.stl", "memory", nullptr, &q);
    CHECK(t.find("  Self-intersections:    skipped (10 triangles cap)\n") != std::string::npos);
    CHECK(t.find("Result:                PASS") != std::string::npos);
    CHECK(stli::format_json(r, "ov.stl", "memory", nullptr, &q).find("\"self_intersections\": null, ") !=
          std::string::npos);

    // Without the check, no line and no key.
    stli::Printability none;
    stli::build_fit(r, {100.0, 100.0, 100.0}, none);
    CHECK(stli::format_text(r, "ov.stl", "memory", nullptr, &none).find("Self-intersections") == std::string::npos);
    CHECK(stli::format_json(r, "ov.stl", "memory", nullptr, &none).find("self_intersections") == std::string::npos);
}

static void test_fill_holes() {
    std::size_t filled = 99;
    Mesh m = stli::fill_holes(stli::make_cube_with_hole(10.0), 1e-6, 64, filled);
    CHECK(filled == 1);
    CHECK(m.tris.size() == 14);  // the 4-edge loop gets a 4-triangle fan
    Report r = stli::analyze(m);
    CHECK(r.watertight && r.pass());
    CHECK(approx(r.signed_volume, 1000.0));

    // Two separate holes: top and bottom removed.
    Mesh two = stli::make_cube(10.0);
    two.tris.erase(two.tris.begin(), two.tris.begin() + 4);
    CHECK(stli::analyze(two).open_edges == 8);
    m = stli::fill_holes(two, 1e-6, 64, filled);
    CHECK(filled == 2 && m.tris.size() == 16);
    r = stli::analyze(m);
    CHECK(r.pass() && approx(r.signed_volume, 1000.0));

    // A loop with more than MAX edges is skipped.
    m = stli::fill_holes(stli::make_cube_with_hole(10.0), 1e-6, 3, filled);
    CHECK(filled == 0 && m.tris.size() == 10);
    m = stli::fill_holes(stli::make_cube_with_hole(10.0), 1e-6, 4, filled);
    CHECK(filled == 1);

    // A fin on a non-manifold edge is not touched: its open edges do not close a loop.
    Mesh fin = stli::make_cube(10.0);
    fin.tris.push_back(stli::make_triangle({0, 0, 0}, {10, 0, 0}, {5, -10, 0}));
    m = stli::fill_holes(fin, 1e-6, 64, filled);
    CHECK(filled == 0 && m.tris.size() == 13);
    CHECK(stli::analyze(m).nonmanifold_edges == 1);

    // Repair then fill: zero orientation conflicts, also when a face next to the hole was flipped.
    Mesh bad = stli::make_cube_with_hole(10.0);
    bad.tris[0] = stli::make_triangle(bad.tris[0].v[0], bad.tris[0].v[2], bad.tris[0].v[1]);
    stli::RepairStats st;
    m = stli::fill_holes(stli::repair(bad, 1e-6, st), 1e-6, 64, filled);
    r = stli::analyze(m);
    CHECK(filled == 1 && r.orientation_conflicts == 0 && r.inverted_faces == 0 && r.pass());

    m = stli::fill_holes(stli::repair(read_or_empty("cube_hole.stl"), 1e-6, st), 1e-6, 64, filled);
    r = stli::analyze(m);
    CHECK(filled == 1 && r.orientation_conflicts == 0 && r.pass());

    // A closed mesh and an empty mesh do not change.
    m = stli::fill_holes(stli::make_cube(10.0), 1e-6, 64, filled);
    CHECK(filled == 0 && m.tris.size() == 12);
    m = stli::fill_holes(Mesh{}, 1e-6, 64, filled);
    CHECK(filled == 0 && m.tris.empty());
}

static void test_props_clean() {
    Mesh mixed = read_or_empty("mixed_defects.stl");
    Report r0 = stli::analyze(mixed);
    stli::Props p0 = stli::properties(mixed, r0);
    Mesh clean = stli::drop_bad_faces(mixed, 1e-6);
    CHECK(clean.tris.size() == 13 && clean.format == "ascii");
    Report r1 = stli::analyze(clean);
    stli::Props p1 = stli::properties(clean, r1);
    CHECK(r1.degenerate == 0 && r1.duplicate == 0 && r1.nonmanifold_edges == 1);
    CHECK(approx(r0.surface_area, 700.0) && approx(r1.surface_area, 650.0));
    // All dropped faces lie in z = 0, so the signed volume stays 1000. The surface center moves.
    CHECK(approx(r0.signed_volume, 1000.0) && approx(r1.signed_volume, 1000.0));
    CHECK(p0.com_basis == "surface" && p1.com_basis == "surface");
    CHECK(approx(p0.center_of_mass[2], 3000.0 / 700.0));
    CHECK(approx(p1.center_of_mass[2], 3000.0 / 650.0));

    // A clean cube gives the same values.
    Mesh cube = stli::make_cube(10.0);
    Mesh cc = stli::drop_bad_faces(cube, 1e-6);
    CHECK(cc.tris.size() == 12);
    stli::Props a = stli::properties(cube, stli::analyze(cube));
    stli::Props b = stli::properties(cc, stli::analyze(cc));
    CHECK(a.com_basis == b.com_basis && approx(a.center_of_mass[0], b.center_of_mass[0]) &&
          approx(a.center_of_mass[2], b.center_of_mass[2]) && approx(a.principal_dims[0], b.principal_dims[0]));

    // The text line and JSON key show only when clean is set.
    CHECK(stli::format_json(r1, "m.stl", "ascii", &p1, nullptr).find("props_clean") == std::string::npos);
    p1.clean = true;
    CHECK(stli::format_json(r1, "m.stl", "ascii", &p1, nullptr).find("\"props_clean\": true, ") != std::string::npos);
    CHECK(stli::format_text(r1, "m.stl", "ascii", &p1, nullptr).find("  Props clean:           yes\n") !=
          std::string::npos);
}

static void test_obj_forward_and_continuation() {
    Mesh q;
    std::string err;
    // Vertices after the face that uses them.
    CHECK(stli::parse_obj("f 1 2 3\nv 0 0 0\nv 1 0 0\nv 0 1 0\n", q, err));
    CHECK(q.tris.size() == 1 && approx(q.tris[0].normal[2], 1.0));

    // A trailing backslash joins the next line, also with CRLF line ends and on a "v" line.
    CHECK(stli::parse_obj("v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nf 1 2 \\\n 3 4\n", q, err));
    CHECK(q.tris.size() == 2);
    CHECK(stli::parse_obj("v 0 0 0\r\nv 1 0 0\r\nv 0 1 0\r\nf 1 \\\r\n2 \\\r\n3\r\n", q, err));
    CHECK(q.tris.size() == 1);
    CHECK(stli::parse_obj("v 0 \\\n0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n", q, err));
    CHECK(q.tris.size() == 1);

    // An index above the vertex count is still an error. The line number is the first line of the face.
    CHECK(!stli::parse_obj("f 1 2 4\nv 0 0 0\nv 1 0 0\nv 0 1 0\n", q, err));
    CHECK(err.find("line 1") != std::string::npos);
    CHECK(!stli::parse_obj("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 \\\n2 9\n", q, err));
    CHECK(err.find("line 4") != std::string::npos);

    // Negative indices count back from the vertices before the face line, as before.
    CHECK(stli::parse_obj("v 0 0 0\nv 1 0 0\nv 0 1 0\nf -3 -2 -1\nv 5 5 5\n", q, err));
    CHECK(q.tris.size() == 1 && approx(q.tris[0].v[2][1], 1.0));
    CHECK(!stli::parse_obj("f -1 -2 -3\nv 0 0 0\nv 1 0 0\nv 0 1 0\n", q, err));

    // The old sample gives the same result.
    Mesh m = read_or_empty("pyramid.obj");
    Report r = stli::analyze(m);
    CHECK(m.tris.size() == 6 && r.unique_vertices == 5 && r.edges == 9);
    CHECK(r.pass() && approx(r.signed_volume, 200.0));
}

// ---------- round 2: weld near, size table, triangle quality, table output ----------

static void test_weld_near() {
    // One corner moves to x = -0.009: 0.9 T from the cube corner, but in the next grid cell (T = 0.01).
    Mesh m = stli::make_cube(10.0);
    m.tris[0].v[0] = {-0.009, 0.0, 0.0};
    Report off = stli::analyze(m, 0.01);
    CHECK(off.unique_vertices == 9 && off.open_edges > 0 && !off.watertight);
    Report on = stli::analyze(m, 0.01, true);
    CHECK(on.unique_vertices == 8 && on.open_edges == 0 && on.watertight && on.pass());
    CHECK(stli::analyze(m, 0.01, false).unique_vertices == 9);  // false is the default

    // The sample file has the same corner.
    Mesh s = read_or_empty("near_split.stl");
    CHECK(s.tris.size() == 12 && !stli::analyze(s, 0.01).pass() && stli::analyze(s, 0.01, true).pass());

    // A clean cube is the same with and without the merge, also in the text and JSON output.
    Mesh cube = stli::make_cube(10.0);
    Report a = stli::analyze(cube, 1e-6);
    Report b = stli::analyze(cube, 1e-6, true);
    CHECK(b.unique_vertices == 8 && b.edges == 18 && b.pass());
    CHECK(stli::format_text(a, "c.stl", "memory") == stli::format_text(b, "c.stl", "memory"));
    CHECK(stli::format_json(a, "c.stl", "memory") == stli::format_json(b, "c.stl", "memory"));
    CHECK(stli::format_text(stli::analyze(cube), "c.stl", "memory") == stli::format_text(a, "c.stl", "memory"));

    // A chain: 0, 0.9 T and 1.8 T are in three cells. The ends are 1.8 T apart but join through the middle.
    Mesh chain;
    chain.tris.push_back(stli::make_triangle({0.0, 0.0, 0.0}, {5, 0, 0}, {0, 5, 0}));
    chain.tris.push_back(stli::make_triangle({0.009, 0.0, 0.0}, {5, 0, 3}, {0, 5, 3}));
    chain.tris.push_back(stli::make_triangle({0.018, 0.0, 0.0}, {5, 0, 6}, {0, 5, 6}));
    CHECK(stli::analyze(chain, 0.01).unique_vertices == 9);
    CHECK(stli::analyze(chain, 0.01, true).unique_vertices == 7);

    // Points more than T apart in neighbor cells stay apart.
    Mesh apart = stli::make_cube(10.0);
    apart.tris[0].v[0] = {-0.011, 0.0, 0.0};
    CHECK(stli::analyze(apart, 0.01, true).unique_vertices == 9);

    // Overflow check: a coordinate of 1e18 grid cells or more fails the check (the CLI then exits 2).
    CHECK(stli::weld_grid_ok(cube, 1e-6));
    CHECK(stli::weld_grid_ok(Mesh{}, 1e-6));
    Mesh huge = read_or_empty("huge_coords.stl");
    CHECK(huge.tris.size() == 1);
    CHECK(!stli::weld_grid_ok(huge, 0.001));
    CHECK(stli::weld_grid_ok(huge, 1.0));
    CHECK(stli::analyze(huge, 1.0, true).unique_vertices == 3);
}

static void test_size_table() {
    Report r = stli::analyze(stli::make_cube(10.0));
    std::vector<stli::SizeRow> rows = stli::size_table(r, {300.0, 300.0, 300.0});
    CHECK(rows.size() == 5);
    const char* units[5] = {"mm", "cm", "m", "in", "ft"};
    const double sizes[5] = {10.0, 100.0, 10000.0, 254.0, 3048.0};
    const bool fits[5] = {true, true, false, true, false};
    for (int i = 0; i < 5 && i < static_cast<int>(rows.size()); ++i) {
        const stli::SizeRow& row = rows[static_cast<std::size_t>(i)];
        double f = 0.0;
        CHECK(row.unit == units[i]);
        CHECK(stli::unit_factor(units[i], "mm", f) && row.factor == f);
        CHECK(approx(row.size_mm[0], sizes[i]) && approx(row.size_mm[1], sizes[i]) && approx(row.size_mm[2], sizes[i]));
        CHECK(row.fits == fits[i]);
    }

    // Output: rows only with the flag; fits marks only with a build volume; the exit rule does not change.
    stli::Printability p;
    p.has_size_table = true;
    std::string t = stli::format_text(r, "c.stl", "memory", nullptr, &p);
    CHECK(t.find("  Size if mm:            10 x 10 x 10 mm\n") != std::string::npos);
    CHECK(t.find("  Size if ft:            3048 x 3048 x 3048 mm\n") != std::string::npos);
    CHECK(t.find("fits") == std::string::npos);
    CHECK(!stli::extra_defect(&p));
    std::string j = stli::format_json(r, "c.stl", "memory", nullptr, &p);
    CHECK(j.find("{\"unit\": \"in\", \"factor\": 25.4, \"size_mm\": [254, 254, 254]}") != std::string::npos);
    CHECK(j.find("\"fits\"") == std::string::npos);

    stli::build_fit(r, {300.0, 300.0, 300.0}, p);
    t = stli::format_text(r, "c.stl", "memory", nullptr, &p);
    CHECK(t.find("  Size if in:            254 x 254 x 254 mm: fits\n") != std::string::npos);
    CHECK(t.find("  Size if m:             10000 x 10000 x 10000 mm: too big\n") != std::string::npos);
    CHECK(t.find("Result:                PASS") != std::string::npos);
    CHECK(!stli::extra_defect(&p));
    j = stli::format_json(r, "c.stl", "memory", nullptr, &p);
    CHECK(j.find("\"size_mm\": [10000, 10000, 10000], \"fits\": false}") != std::string::npos);

    // Without the flag there is no row and no key.
    stli::Printability none;
    CHECK(stli::format_text(r, "c.stl", "memory", nullptr, &none).find("Size if") == std::string::npos);
    CHECK(stli::format_json(r, "c.stl", "memory", nullptr, &none).find("size_table") == std::string::npos);
}

static void test_quality() {
    stli::Quality q = stli::triangle_quality(stli::make_cube(10.0), 1e-6, 1.0);
    CHECK(q.measured == 12);
    CHECK(approx(q.min_angle_deg, 45.0));
    CHECK(approx(q.min_edge, 10.0) && approx(q.max_edge, 10.0 * std::sqrt(2.0)));
    CHECK(q.slivers == 0 && approx(q.sliver_deg, 1.0));

    Mesh eq;
    eq.tris.push_back(stli::make_triangle({0, 0, 0}, {2, 0, 0}, {1, std::sqrt(3.0), 0}));
    q = stli::triangle_quality(eq, 1e-6, 1.0);
    CHECK(q.measured == 1 && approx(q.min_angle_deg, 60.0) && approx(q.min_edge, 2.0));

    // A sliver: the angle at the first corner is atan(0.01 / 5), about 0.11 deg.
    Mesh sl = stli::make_cube(10.0);
    sl.tris.push_back(stli::make_triangle({0, 0, 20}, {10, 0, 20}, {5, 0.01, 20}));
    q = stli::triangle_quality(sl, 1e-6, 1.0);
    CHECK(q.measured == 13 && q.slivers == 1);
    CHECK(approx(q.min_angle_deg, std::atan(0.01 / 5.0) * 180.0 / std::acos(-1.0)));
    CHECK(stli::triangle_quality(sl, 1e-6, 0.1).slivers == 0);
    CHECK(stli::triangle_quality(sl, 1e-6, 50.0).slivers == 13);

    // Degenerate triangles are left out: collinear and repeated corners.
    Mesh dg = stli::make_cube(10.0);
    dg.tris.push_back(stli::make_triangle({0, 0, 0}, {5, 0, 0}, {10, 0, 0}));
    dg.tris.push_back(stli::make_triangle({1, 1, 1}, {1, 1, 1}, {2, 2, 2}));
    q = stli::triangle_quality(dg, 1e-6, 1.0);
    CHECK(q.measured == 12 && q.slivers == 0 && approx(q.min_angle_deg, 45.0) && approx(q.min_edge, 10.0));
    CHECK(stli::triangle_quality(Mesh{}, 1e-6, 1.0).measured == 0);

    // Output: the text lines and the JSON key; the result does not change.
    Mesh cube = stli::make_cube(10.0);
    Report r = stli::analyze(cube);
    q = stli::triangle_quality(cube, 1e-6, 1.0);
    std::string t = stli::format_text(r, "c.stl", "memory", nullptr, nullptr, &q);
    CHECK(t.find("  Edge length min/max:   10 / 14.1421356\n") != std::string::npos);
    CHECK(t.find("  Min angle:             45 deg\n") != std::string::npos);
    CHECK(t.find("  Sliver triangles:      0 (min angle below 1 deg)\n") != std::string::npos);
    CHECK(t.find("Result:                PASS") != std::string::npos);
    std::string j = stli::format_json(r, "c.stl", "memory", nullptr, nullptr, &q);
    CHECK(j.find("\"quality\": {\"triangles\": 12, \"min_edge\": 10, \"max_edge\": 14.1421356, "
                 "\"min_angle_deg\": 45, \"sliver_deg\": 1, \"slivers\": 0}, ") != std::string::npos);
    stli::Quality empty;
    CHECK(stli::format_json(r, "c.stl", "memory", nullptr, nullptr, &empty).find("\"quality\": null, ") !=
          std::string::npos);
    CHECK(stli::format_text(r, "c.stl", "memory", nullptr, nullptr, &empty).find("n/a (no valid triangles)") !=
          std::string::npos);
    CHECK(stli::format_json(r, "c.stl", "memory", nullptr, nullptr).find("quality") == std::string::npos);
}

static void test_table() {
    std::vector<stli::TableRow> rows;
    const char* names[3] = {"cube.stl", "cube_hole.stl", "flipped_face.stl"};
    for (const char* n : names) {
        stli::TableRow row;
        row.name = std::string("samples/") + n;
        Mesh m;
        row.read_ok = stli::read_mesh(std::string(SAMPLES_DIR) + "/" + n, m, row.error);
        row.format = m.format;
        row.report = stli::analyze(m);
        rows.push_back(row);
    }
    stli::TableRow missing;
    missing.name = "missing.stl";
    missing.error = "cannot open file";
    rows.push_back(missing);

    std::string t = stli::format_table(rows);
    CHECK(t ==
          "name                      format  triangles  shells  watertight  defects\n"
          "samples/cube.stl          ascii   12         1       yes         none\n"
          "samples/cube_hole.stl     ascii   10         1       no          open edges\n"
          "samples/flipped_face.stl  ascii   12         1       yes         orientation conflicts, inverted faces\n"
          "missing.stl               -       -          -       -           error: cannot open file\n"
          "4 files: 1 pass, 2 fail, 1 unreadable\n");

    CHECK(stli::format_table({}) == "name  format  triangles  shells  watertight  defects\n"
                                    "0 files: 0 pass, 0 fail, 0 unreadable\n");
}

int main() {
    test_cube();
    test_cube_with_hole();
    test_flipped_face();
    test_inside_out();
    test_degenerate();
    test_duplicate();
    test_nonmanifold();
    test_normal_mismatch();
    test_weld_tolerance();
    test_binary_round_trip();
    test_binary_header_starts_with_solid();
    test_ascii_round_trip();
    test_ascii_uppercase_keywords();
    test_bad_input();
    test_empty_mesh();
    test_json();
    test_text();
    test_samples();
    test_shells();
    test_props_two_cubes();
    test_props_cube_and_open();
    test_principal_rotated_box();
    test_overhang();
    test_build_fit();
    test_extra_output();
    test_repair_flipped_face();
    test_repair_inside_out_per_shell();
    test_repair_removes_bad_faces();
    test_repair_open_patch_majority();
    test_repair_sample();
    test_units_and_convert();
    test_svg();
    test_obj();
    test_self_intersections();
    test_self_intersect_output();
    test_fill_holes();
    test_props_clean();
    test_obj_forward_and_continuation();
    test_weld_near();
    test_size_table();
    test_quality();
    test_table();
    std::cout << g_pass << " checks passed, " << g_fail << " failed\n";
    return g_fail == 0 ? 0 : 1;
}
