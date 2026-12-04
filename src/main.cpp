// stl-inspect command line tool.
#include "stl.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <system_error>
#include <vector>

namespace {

const char* kUsage =
    "usage:\n"
    "  stl-inspect [--json] [--weld TOL] [--props [--props-clean]] [--overhang DEG] [--build-volume XxYxZ]\n"
    "              [--self-intersect [N]] [--weld-near] [--size-table] [--quality [--sliver-deg D]] FILE...\n"
    "                                                 check mesh files\n"
    "  stl-inspect --table [--weld TOL [--weld-near]] FILE...\n"
    "                                                 one summary line per file\n"
    "  stl-inspect --repair IN OUT.stl [--ascii] [--weld TOL] [--fill-holes [MAX]]\n"
    "                                                 remove bad faces, fix winding, write a new file\n"
    "  stl-inspect --convert IN OUT.stl [--ascii] [--scale F | --units FROM:TO]\n"
    "                                                 write binary (default) or ASCII STL\n"
    "  stl-inspect --svg IN OUT.svg [--weld TOL]      write a wireframe (front, top, right views)\n"
    "  stl-inspect --generate KIND OUT.stl [--ascii] [--size S]\n"
    "                                                 write a synthetic mesh\n"
    "  stl-inspect --demo [DIR]                       generate and check all kinds\n"
    "FILE, IN: .stl (binary or ASCII) or .obj (Wavefront)\n"
    "KIND: cube | cube-hole | flipped-face | two-cubes\n"
    "UNITS: mm | cm | m | in | ft\n"
    "exit code: 0 = no defects, 1 = defects found, 2 = usage or read error\n";

int usage_error(const std::string& msg) {
    std::cerr << "error: " << msg << "\n" << kUsage;
    return 2;
}

int file_error(const std::string& path, const std::string& err) {
    std::cerr << "error: " << path << ": " << err << "\n";
    return 2;
}

bool to_double(const std::string& s, double& out) {
    try {
        std::size_t used = 0;
        out = std::stod(s, &used);
        return used == s.size();
    } catch (...) {
        return false;
    }
}

// "220x220x250" -> {220, 220, 250}. All three must be positive.
bool to_box(const std::string& s, stli::Vec3& out) {
    std::size_t start = 0;
    for (int k = 0; k < 3; ++k) {
        std::size_t x = (k < 2) ? s.find_first_of("xX", start) : s.size();
        if (x == std::string::npos) return false;
        if (!to_double(s.substr(start, x - start), out[k]) || !(out[k] > 0.0)) return false;
        start = x + 1;
    }
    return true;
}

// "64" -> 64. Digits only, at most 9 of them, so the value cannot overflow.
bool to_count(const std::string& s, std::size_t& out) {
    if (s.empty() || s.size() > 9) return false;
    std::size_t v = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return false;
        v = v * 10 + static_cast<std::size_t>(c - '0');
    }
    out = v;
    return true;
}

// Options for --repair, --convert and --svg.
struct Opts {
    std::vector<std::string> pos;
    bool ascii = false;
    double weld = 1e-6;
    double scale = 1.0;
    bool scale_set = false;
    bool fill = false;
    std::size_t fill_max = 64;
};

// Parse args after the mode flag. allowed lists the options this mode takes, each with spaces around it.
bool parse_opts(const std::vector<std::string>& args, const std::string& allowed, Opts& o, std::string& err) {
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (a.size() < 2 || a[0] != '-') {
            o.pos.push_back(a);
            continue;
        }
        if (allowed.find(" " + a + " ") == std::string::npos) {
            err = "option '" + a + "' is not valid with " + args[0];
            return false;
        }
        bool has_value = i + 1 < args.size();
        if (a == "--ascii") {
            o.ascii = true;
        } else if (a == "--weld") {
            if (!has_value || !to_double(args[i + 1], o.weld) || !(o.weld > 0.0)) {
                err = "--weld needs a positive number";
                return false;
            }
            ++i;
        } else if (a == "--scale" || a == "--units") {
            if (o.scale_set) {
                err = "give --scale or --units once";
                return false;
            }
            o.scale_set = true;
            std::string v = has_value ? args[i + 1] : "";
            std::size_t colon = v.find(':');
            bool ok = (a == "--scale")
                          ? to_double(v, o.scale) && o.scale > 0.0
                          : colon != std::string::npos &&
                                stli::unit_factor(v.substr(0, colon), v.substr(colon + 1), o.scale);
            if (!has_value || !ok) {
                err = (a == "--scale") ? "--scale needs a positive number" : "--units needs FROM:TO, e.g. in:mm";
                return false;
            }
            ++i;
        } else if (a == "--fill-holes") {
            o.fill = true;
            // The optional MAX is the next argument when it is all digits.
            if (has_value && to_count(args[i + 1], o.fill_max)) {
                if (o.fill_max < 3) {
                    err = "--fill-holes MAX must be 3 or more";
                    return false;
                }
                ++i;
            }
        }
    }
    return true;
}

bool write_text(const std::string& path, const std::string& data, std::string& err) {
    std::ofstream f(path, std::ios::binary);
    if (!f) {
        err = "cannot create file";
        return false;
    }
    f.write(data.data(), static_cast<std::streamsize>(data.size()));
    if (!f) {
        err = "write failed";
        return false;
    }
    return true;
}

int run_generate(const std::string& kind, const std::string& out, bool ascii, double size) {
    stli::Mesh mesh;
    if (!stli::make_named(kind, size, mesh)) return usage_error("unknown KIND '" + kind + "'");
    std::string err;
    if (!stli::write_stl(out, mesh, ascii, err)) return file_error(out, err);
    std::cout << "wrote " << out << " (" << kind << ", " << mesh.tris.size() << " triangles, "
              << (ascii ? "ascii" : "binary") << ")\n";
    return 0;
}

// Repair, write, read the new file back and report on it.
int run_repair(const Opts& o) {
    const std::string& in = o.pos[0];
    const std::string& out = o.pos[1];
    stli::Mesh mesh, back;
    std::string err;
    if (!stli::read_mesh(in, mesh, err)) return file_error(in, err);
    stli::RepairStats st;
    stli::Mesh fixed = stli::repair(mesh, o.weld, st);
    std::size_t filled = 0;
    if (o.fill) fixed = stli::fill_holes(fixed, o.weld, o.fill_max, filled);
    if (!stli::write_stl(out, fixed, o.ascii, err)) return file_error(out, err);
    if (!stli::read_stl(out, back, err)) return file_error(out, err);
    stli::Report r = stli::analyze(back, o.weld);
    std::cout << "Repair: " << in << " -> " << out << "\n"
              << "  Removed degenerate:    " << st.removed_degenerate << "\n"
              << "  Removed duplicate:     " << st.removed_duplicate << "\n"
              << "  Flipped faces:         " << st.flipped << "\n"
              << "  Normals rewritten:     " << st.normals_rewritten << "\n";
    if (o.fill) std::cout << "  Holes filled:          " << filled << "\n";
    std::cout << "\n" << stli::format_text(r, out, back.format);
    return r.pass() ? 0 : 1;
}

int run_convert(const Opts& o) {
    const std::string& in = o.pos[0];
    const std::string& out = o.pos[1];
    stli::Mesh mesh;
    std::string err;
    if (!stli::read_mesh(in, mesh, err)) return file_error(in, err);
    stli::scale_mesh(mesh, o.scale);
    if (!stli::write_stl(out, mesh, o.ascii, err)) return file_error(out, err);
    std::cout << "wrote " << out << " (" << mesh.tris.size() << " triangles, " << (o.ascii ? "ascii" : "binary")
              << ", scale " << o.scale << ")\n";
    return 0;
}

int run_svg(const Opts& o) {
    const std::string& in = o.pos[0];
    const std::string& out = o.pos[1];
    stli::Mesh mesh;
    std::string err;
    if (!stli::read_mesh(in, mesh, err)) return file_error(in, err);
    if (!write_text(out, stli::to_svg(mesh, o.weld), err)) return file_error(out, err);
    std::cout << "wrote " << out << " (svg, front/top/right views, " << mesh.tris.size() << " triangles)\n";
    return 0;
}

const char* kGridError = "coordinates too large for the weld grid (--weld-near)";

// One line per file. Exit 2 when a file cannot be read, else 1 when a file has defects, else 0.
int run_table(const std::vector<std::string>& files, double tol, bool weld_near) {
    std::vector<stli::TableRow> rows;
    bool read_error = false;
    bool defects = false;
    for (const std::string& f : files) {
        stli::TableRow row;
        row.name = f;
        stli::Mesh mesh;
        row.read_ok = stli::read_mesh(f, mesh, row.error);
        if (row.read_ok && weld_near && !stli::weld_grid_ok(mesh, tol)) {
            row.read_ok = false;
            row.error = kGridError;
        }
        if (row.read_ok) {
            row.format = mesh.format;
            row.report = stli::analyze(mesh, tol, weld_near);
            if (!row.report.pass()) defects = true;
        } else {
            read_error = true;
        }
        rows.push_back(row);
    }
    std::cout << stli::format_table(rows);
    if (read_error) return 2;
    return defects ? 1 : 0;
}

// Generate each synthetic mesh, read it back from disk, and check that the verdict is the expected one.
int run_demo(const std::string& dir) {
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        std::cerr << "error: cannot create " << dir << ": " << ec.message() << "\n";
        return 2;
    }
    struct Case { const char* kind; bool ascii; bool expect_pass; };
    const Case cases[] = {{"cube", false, true}, {"cube-hole", false, false}, {"flipped-face", true, false}};
    bool all_ok = true;
    for (const Case& c : cases) {
        std::string path = (std::filesystem::path(dir) / (std::string(c.kind) + ".stl")).string();
        stli::Mesh mesh;
        stli::make_named(c.kind, 10.0, mesh);
        std::string err;
        stli::Mesh back;
        if (!stli::write_stl(path, mesh, c.ascii, err) || !stli::read_stl(path, back, err)) {
            std::cerr << "error: " << path << ": " << err << "\n";
            return 2;
        }
        stli::Report r = stli::analyze(back);
        std::cout << stli::format_text(r, path, back.format) << "\n";
        if (r.pass() != c.expect_pass) all_ok = false;
    }
    std::cout << (all_ok ? "Demo OK: cube passed, cube-hole and flipped-face failed as expected.\n"
                         : "Demo FAILED: a verdict did not match the expected one.\n");
    return all_ok ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    std::vector<std::string> args(argv + 1, argv + argc);
    if (args.empty() || args[0] == "-h" || args[0] == "--help") {
        std::cout << kUsage;
        return args.empty() ? 2 : 0;
    }

    if (args[0] == "--demo") {
        if (args.size() > 2) return usage_error("--demo takes at most one DIR");
        return run_demo(args.size() == 2 ? args[1] : "demo-out");
    }

    if (args[0] == "--repair" || args[0] == "--convert" || args[0] == "--svg") {
        const std::string allowed = args[0] == "--repair"    ? " --ascii --weld --fill-holes "
                                    : args[0] == "--convert" ? " --ascii --scale --units "
                                                             : " --weld ";
        Opts o;
        std::string err;
        if (!parse_opts(args, allowed, o, err)) return usage_error(err);
        if (o.pos.size() != 2) return usage_error(args[0] + " needs IN and OUT");
        if (args[0] == "--repair") return run_repair(o);
        if (args[0] == "--convert") return run_convert(o);
        return run_svg(o);
    }

    if (args[0] == "--generate") {
        std::vector<std::string> pos;
        bool ascii = false;
        double size = 10.0;
        for (std::size_t i = 1; i < args.size(); ++i) {
            if (args[i] == "--ascii") {
                ascii = true;
            } else if (args[i] == "--size") {
                if (i + 1 >= args.size() || !to_double(args[i + 1], size) || !(size > 0.0))
                    return usage_error("--size needs a positive number");
                ++i;
            } else {
                pos.push_back(args[i]);
            }
        }
        if (pos.size() != 2) return usage_error("--generate needs KIND and OUT.stl");
        return run_generate(pos[0], pos[1], ascii, size);
    }

    bool json = false;
    bool props = false;
    bool want_overhang = false;
    double overhang_deg = 45.0;
    bool want_build = false;
    stli::Vec3 build{};
    bool want_self = false;
    std::size_t self_cap = 5000;
    bool props_clean = false;
    double tol = 1e-6;
    bool weld_set = false;
    bool weld_near = false;
    bool want_size_table = false;
    bool want_quality = false;
    bool sliver_set = false;
    double sliver_deg = 1.0;
    bool table = false;
    std::vector<std::string> files;
    for (std::size_t i = 0; i < args.size(); ++i) {
        bool has_value = i + 1 < args.size();
        if (args[i] == "--json") {
            json = true;
        } else if (args[i] == "--weld-near") {
            weld_near = true;
        } else if (args[i] == "--size-table") {
            want_size_table = true;
        } else if (args[i] == "--quality") {
            want_quality = true;
        } else if (args[i] == "--sliver-deg") {
            if (!has_value || !to_double(args[i + 1], sliver_deg) || !(sliver_deg > 0.0 && sliver_deg <= 60.0))
                return usage_error("--sliver-deg needs an angle above 0 and up to 60");
            sliver_set = true;
            ++i;
        } else if (args[i] == "--table") {
            table = true;
        } else if (args[i] == "--props") {
            props = true;
        } else if (args[i] == "--props-clean") {
            props_clean = true;
        } else if (args[i] == "--self-intersect") {
            want_self = true;
            // The optional N is the next argument when it is all digits.
            if (has_value && to_count(args[i + 1], self_cap)) {
                if (self_cap == 0) return usage_error("--self-intersect N must be 1 or more");
                ++i;
            }
        } else if (args[i] == "--weld") {
            if (!has_value || !to_double(args[i + 1], tol) || !(tol > 0.0))
                return usage_error("--weld needs a positive number");
            weld_set = true;
            ++i;
        } else if (args[i] == "--overhang") {
            if (!has_value || !to_double(args[i + 1], overhang_deg) || !(overhang_deg >= 0.0 && overhang_deg <= 90.0))
                return usage_error("--overhang needs an angle from 0 to 90");
            want_overhang = true;
            ++i;
        } else if (args[i] == "--build-volume") {
            if (!has_value || !to_box(args[i + 1], build))
                return usage_error("--build-volume needs XxYxZ, e.g. 220x220x250");
            want_build = true;
            ++i;
        } else if (args[i].size() > 1 && args[i][0] == '-') {
            return usage_error("unknown option '" + args[i] + "'");
        } else {
            files.push_back(args[i]);
        }
    }
    if (props_clean && !props) return usage_error("--props-clean needs --props");
    if (weld_near && !weld_set) return usage_error("--weld-near needs --weld TOL");
    if (sliver_set && !want_quality) return usage_error("--sliver-deg needs --quality");
    if (table && (json || props || want_overhang || want_build || want_self || want_size_table || want_quality))
        return usage_error("--table takes only --weld and --weld-near");
    if (files.empty()) return usage_error("no input files");
    if (table) return run_table(files, tol, weld_near);

    bool read_error = false;
    bool defects = false;
    if (json) std::cout << "{\"files\": [\n";
    for (std::size_t i = 0; i < files.size(); ++i) {
        const std::string& f = files[i];
        stli::Mesh mesh;
        std::string err;
        std::string sep = (i + 1 < files.size()) ? ",\n" : "\n";
        bool ok = stli::read_mesh(f, mesh, err);
        if (ok && weld_near && !stli::weld_grid_ok(mesh, tol)) {
            ok = false;
            err = kGridError;
        }
        if (!ok) {
            read_error = true;
            if (json)
                std::cout << "  {\"file\": \"" << stli::json_escape(f) << "\", \"error\": \"" << stli::json_escape(err)
                          << "\"}" << sep;
            else
                std::cerr << "error: " << f << ": " << err << "\n";
            continue;
        }
        if (props_clean) mesh = stli::drop_bad_faces(mesh, tol);  // report and properties use the clean mesh
        stli::Report r = stli::analyze(mesh, tol, weld_near);
        stli::Props pr;
        if (props) {
            pr = stli::properties(mesh, r);
            pr.clean = props_clean;
        }
        stli::Printability pt;
        if (want_overhang) stli::overhang(mesh, overhang_deg, pt);
        if (want_build) stli::build_fit(r, build, pt);
        if (want_self) stli::self_intersect(mesh, tol, self_cap, pt);
        pt.has_size_table = want_size_table;
        stli::Quality q;
        if (want_quality) q = stli::triangle_quality(mesh, tol, sliver_deg);
        const stli::Props* pp = props ? &pr : nullptr;
        const stli::Printability* ptp = (want_overhang || want_build || want_self || want_size_table) ? &pt : nullptr;
        const stli::Quality* qp = want_quality ? &q : nullptr;
        if (!r.pass() || stli::extra_defect(ptp)) defects = true;
        if (json)
            std::cout << "  " << stli::format_json(r, f, mesh.format, pp, ptp, qp) << sep;
        else
            std::cout << stli::format_text(r, f, mesh.format, pp, ptp, qp) << (i + 1 < files.size() ? "\n" : "");
    }
    if (json) std::cout << "]}\n";
    if (read_error) return 2;
    return defects ? 1 : 0;
}
