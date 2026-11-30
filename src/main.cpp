// stl-inspect command line tool.
#include "stl.h"

#include <filesystem>
#include <iostream>
#include <string>
#include <system_error>
#include <vector>

namespace {

const char* kUsage =
    "usage:\n"
    "  stl-inspect [--json] [--weld TOL] FILE...      check STL files\n"
    "  stl-inspect --generate KIND OUT.stl [--ascii] [--size S]\n"
    "                                                 write a synthetic mesh\n"
    "  stl-inspect --demo [DIR]                       generate and check all kinds\n"
    "KIND: cube | cube-hole | flipped-face\n"
    "exit code: 0 = no defects, 1 = defects found, 2 = usage or read error\n";

int usage_error(const std::string& msg) {
    std::cerr << "error: " << msg << "\n" << kUsage;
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

int run_generate(const std::string& kind, const std::string& out, bool ascii, double size) {
    stli::Mesh mesh;
    if (!stli::make_named(kind, size, mesh)) return usage_error("unknown KIND '" + kind + "'");
    std::string err;
    if (!stli::write_stl(out, mesh, ascii, err)) {
        std::cerr << "error: " << out << ": " << err << "\n";
        return 2;
    }
    std::cout << "wrote " << out << " (" << kind << ", " << mesh.tris.size() << " triangles, "
              << (ascii ? "ascii" : "binary") << ")\n";
    return 0;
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
    double tol = 1e-6;
    std::vector<std::string> files;
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "--json") {
            json = true;
        } else if (args[i] == "--weld") {
            if (i + 1 >= args.size() || !to_double(args[i + 1], tol) || !(tol > 0.0))
                return usage_error("--weld needs a positive number");
            ++i;
        } else if (args[i].size() > 1 && args[i][0] == '-') {
            return usage_error("unknown option '" + args[i] + "'");
        } else {
            files.push_back(args[i]);
        }
    }
    if (files.empty()) return usage_error("no input files");

    bool read_error = false;
    bool defects = false;
    if (json) std::cout << "{\"files\": [\n";
    for (std::size_t i = 0; i < files.size(); ++i) {
        const std::string& f = files[i];
        stli::Mesh mesh;
        std::string err;
        std::string sep = (i + 1 < files.size()) ? ",\n" : "\n";
        if (!stli::read_stl(f, mesh, err)) {
            read_error = true;
            if (json)
                std::cout << "  {\"file\": \"" << stli::json_escape(f) << "\", \"error\": \"" << stli::json_escape(err)
                          << "\"}" << sep;
            else
                std::cerr << "error: " << f << ": " << err << "\n";
            continue;
        }
        stli::Report r = stli::analyze(mesh, tol);
        if (!r.pass()) defects = true;
        if (json)
            std::cout << "  " << stli::format_json(r, f, mesh.format) << sep;
        else
            std::cout << stli::format_text(r, f, mesh.format) << (i + 1 < files.size() ? "\n" : "");
    }
    if (json) std::cout << "]}\n";
    if (read_error) return 2;
    return defects ? 1 : 0;
}
