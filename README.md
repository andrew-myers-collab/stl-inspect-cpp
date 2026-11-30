# stl-inspect-cpp

[![ci](https://github.com/andrew-myers-collab/stl-inspect-cpp/actions/workflows/ci.yml/badge.svg)](https://github.com/andrew-myers-collab/stl-inspect-cpp/actions/workflows/ci.yml)

A 3D printer slicer can fail, or print a bad part, when the STL mesh has holes, duplicate or zero-area
triangles, edges shared by more than two faces, or faces wound the wrong way. `stl-inspect` is a small
C++17 command-line tool that reads binary and ASCII STL files, reports the basic geometry (triangle count,
bounding box, surface area, signed volume) and the common mesh defects, and returns a nonzero exit code
when it finds a defect. That makes it usable as a gate in a build or CI pipeline. It uses only the
C++ standard library.

## Quick start

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure

# Demo: generate 3 synthetic meshes, write them to disk, read them back and check them
./build/stl-inspect --demo demo-out          # Windows: build\Release\stl-inspect.exe --demo demo-out
```

Other commands:

```sh
stl-inspect samples/cube.stl samples/flipped_face.stl       # text report
stl-inspect --json samples/mixed_defects.stl                # JSON report
stl-inspect --weld 0.001 part.stl                           # merge vertices closer than 0.001
stl-inspect --generate cube-hole hole.stl --ascii --size 20 # write a synthetic mesh
```

Exit codes: `0` no defects, `1` defects found, `2` usage error or unreadable file.

## Sample output

Output of `stl-inspect samples/flipped_face.stl`. The GitHub Actions build (Linux GCC) prints the
same numbers for the generated flipped-face mesh in its demo step.

```text
File: samples/flipped_face.stl (ascii)
  Triangles:             12
  Unique vertices:       8
  Edges:                 18
  Bounding box min:      0 0 0
  Bounding box max:      10 10 10
  Size:                  10 x 10 x 10
  Surface area:          600
  Signed volume:         333.333333
  Degenerate triangles:  0
  Duplicate triangles:   0
  Open edges:            0
  Non-manifold edges:    0
  Watertight:            yes
  Orientation conflicts: 4
  Inverted faces:        2
  Normal mismatches:     0
  Result:                FAIL (orientation conflicts, inverted faces)
```

`--json` writes `{"files": [ {...}, ... ]}` with one object per file. Each object has the same fields
plus `"pass"` and a `"defects"` list. An unreadable file gives `{"file": ..., "error": ...}`.

## Checks

| Check | How it works |
|---|---|
| Format detection | Binary if the file size is exactly `84 + 50 * count`; else ASCII if it starts with `solid`. Binary files whose header starts with `solid` are still read as binary. |
| Vertex weld | Vertices snap to a grid of size `--weld` (default `1e-6`). Snapped vertices with the same grid cell are one vertex. |
| Surface area, signed volume | Sum of triangle areas; sum of signed tetrahedron volumes against the origin. Volume is only meaningful for a watertight mesh. |
| Degenerate triangles | Two corners weld to the same vertex, or the area is below `1e-12` times the longest edge squared. They are left out of the edge checks. |
| Duplicate triangles | Same three welded vertices in any order. Only the first copy goes into the edge checks. |
| Open / non-manifold edges | Edge used by 1 face / by 3 or more faces. Watertight means neither exists. |
| Orientation conflicts | An edge where both faces walk the edge in the same direction, so one of them is flipped. |
| Inverted faces | Faces are grouped into connected patches and given a flip flag relative to their neighbors. The smaller group in each patch counts as inverted. A watertight, consistent mesh with negative volume is reported as inside out (all faces inverted). |
| Normal mismatches | The stored facet normal points against the normal from the vertex winding. Zero normals are ignored. |

## Synthetic meshes

`--generate KIND` and `--demo` build meshes in code, with no script:

- `cube`: a closed cube, 12 triangles. Passes.
- `cube-hole`: the cube without its top face. 4 open edges.
- `flipped-face`: the cube with the top face wound the wrong way. 4 orientation conflicts, 2 inverted faces.

`samples/` holds ASCII copies of these three plus `mixed_defects.stl` (one degenerate triangle,
one duplicate, one fin that makes a non-manifold edge and 2 open edges).

## Design notes

- One library (`src/stl.cpp`, `src/stl.h`) holds parsing, writing, analysis, output and the generators.
  `src/main.cpp` is only argument handling.
- Binary values are decoded byte by byte as little endian, so the code does not depend on host byte order.
- Topology uses `std::map` keyed on welded vertex ids. This is O(n log n) and simple; a hash map would be
  faster on very large meshes.
- Tests are a plain executable (`tests/test_stl.cpp`) with a small `CHECK` macro, registered with CTest.
  CTest also runs the CLI to check its exit codes and JSON output.

## Limits

- The code is compiled and tested only in GitHub Actions (`.github/workflows/ci.yml`, Linux GCC and
  Windows MSVC). Other compilers and platforms are not tested.
- No self-intersection check, no hole repair, no shell count, no unit detection.
- The weld grid can split two points that are closer than the tolerance but fall on either side of a
  grid line. Coordinates divided by the tolerance must fit in a 64-bit integer.
- The inverted-face count is a majority vote per patch. On a mesh where half the faces are flipped,
  the choice of which half is "inverted" is arbitrary.
- The whole file is read into memory.

All data in this repository is synthetic.

## License

MIT. See `LICENSE`.
