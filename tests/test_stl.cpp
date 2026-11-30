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
    std::cout << g_pass << " checks passed, " << g_fail << " failed\n";
    return g_fail == 0 ? 0 : 1;
}
