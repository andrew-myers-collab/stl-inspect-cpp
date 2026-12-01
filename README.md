# stl-inspect-cpp

[![ci](https://github.com/andrew-myers-collab/stl-inspect-cpp/actions/workflows/ci.yml/badge.svg)](https://github.com/andrew-myers-collab/stl-inspect-cpp/actions/workflows/ci.yml)

A 3D printer slicer can fail, or print a bad part, when the STL mesh has holes, duplicate or zero-area
triangles, edges shared by more than two faces, or faces wound the wrong way. `stl-inspect` is a small
C++17 command-line tool that reads binary and ASCII STL files, reports the basic geometry (triangle count,
bounding box, surface area, signed volume) and the common mesh defects, and returns a nonzero exit code
when it finds a defect. That makes it usable as a gate in a build or CI pipeline. It can also read
Wavefront OBJ, report shells and mass properties, check printability, repair simple defects, convert
between binary and ASCII STL with a unit scale, and draw an SVG wireframe. It uses only the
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
stl-inspect samples/pyramid.obj                             # OBJ input (any command that takes a mesh)
stl-inspect --props samples/pyramid.obj                     # shells, center of mass, principal dims
stl-inspect --overhang 45 --build-volume 220x220x250 part.stl
stl-inspect --repair samples/flipped_face.stl fixed.stl     # write a repaired copy
stl-inspect --convert samples/cube.stl cube_mm.stl --units in:mm   # binary out; --ascii for text
stl-inspect --svg samples/pyramid.obj pyramid.svg           # orthographic wireframe
stl-inspect --self-intersect samples/overlap_cubes.obj      # count crossing triangle pairs
stl-inspect --repair samples/cube_hole.stl closed.stl --fill-holes   # repair and close simple holes
stl-inspect --props --props-clean samples/mixed_defects.stl # properties without bad faces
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

Without the new options (`--props`, `--props-clean`, `--overhang`, `--build-volume`, `--self-intersect`) the text and JSON output is
byte for byte the same as before. With them, extra lines go in before `Result:` and extra JSON keys go
in before `"pass"`. A unit test checks this.

## Shells and mass properties (`--props`)

- **Shells**: groups of faces joined by shared edges (union-find over the welded edges). Degenerate and
  duplicate faces are left out, as in the other checks. JSON key `shells`.
- **Center of mass**: the solid centroid (sum of signed tetrahedra) when the mesh is watertight and has a
  nonzero volume. Otherwise the area-weighted centroid of the surface. The basis is printed as
  `(volume)` or `(surface)`. An inside-out mesh still gives the correct center.
- **Principal dims**: the surface covariance matrix is diagonalized with Jacobi rotations. The box
  around the vertices along those axes is reported, largest side first. If the world-axis box is not
  smaller than that box, the world-axis box is used, so symmetric parts (cube, square pyramid) keep their
  natural sizes.

Output of `stl-inspect --props --overhang 45 --build-volume 25x25x25 demo-out/two_cubes.stl` after
`stl-inspect --generate two-cubes demo-out/two_cubes.stl`, from the "Feature samples" step of the
GitHub Actions Linux GCC job:

```text
File: demo-out/two_cubes.stl (binary)
  Triangles:             24
  Unique vertices:       16
  Edges:                 36
  Bounding box min:      0 0 0
  Bounding box max:      30 10 30
  Size:                  30 x 10 x 30
  Surface area:          1200
  Signed volume:         2000
  Degenerate triangles:  0
  Duplicate triangles:   0
  Open edges:            0
  Non-manifold edges:    0
  Watertight:            yes
  Orientation conflicts: 0
  Inverted faces:        0
  Normal mismatches:     0
  Shells:                2
  Center of mass:        15 5 15 (volume)
  Principal dims:        42.4264069 x 14.1421356 x 10
  Overhang area:         100 (2 faces past 45 deg)
  Build volume:          25 x 25 x 25: does not fit
  Result:                FAIL (exceeds build volume)
```

The two cubes sit on a 45 degree diagonal in X-Z, so the principal box turns 45 degrees about Y
(60/sqrt(2) x 20/sqrt(2) x 10).

### Clean properties (`--props-clean`)

By default the report and the properties count every triangle, including degenerate and duplicate
ones. With `--props --props-clean`, the tool first removes degenerate and duplicate faces with the
same rules as the checks, then computes the report and the properties on the clean mesh. The output
adds `Props clean: yes` and the JSON key `"props_clean": true`. `--props-clean` without `--props` is a
usage error (exit 2).

On `samples/mixed_defects.stl` the surface area goes from 700 to 650 and the surface center of mass
moves up (z from 3000/700 to 3000/650). The signed volume stays 1000, because both dropped faces lie
in the z = 0 plane and add no volume against the origin. The fin stays, so the result is still FAIL.

## Printability (`--overhang DEG`, `--build-volume XxYxZ`)

- **Overhang area**: total area of faces that face down more steeply than `DEG` from vertical. In
  numbers: unit normal z below `-sin(DEG)`. Faces that touch only the lowest z (the bed) do not count.
  A 45 degree threshold is a common slicer default. This is a report only; it does not change the exit code.
- **Build volume**: the bounding box must fit inside `X x Y x Z` as placed. If it does not fit, the
  result is `FAIL (exceeds build volume)` and the exit code is 1. The output also says when the part
  would fit after the axes are swapped in 90 degree steps (`fits only when rotated`).

## Self-intersection (`--self-intersect [N]`)

Counts the pairs of triangles that cross each other. `N` is a triangle cap (default 5000), because
the check compares every pair (O(n^2)).

1. Leave out degenerate triangles.
2. For each pair `i < j`, skip it when the bounding boxes do not overlap or the two triangles share a
   welded vertex (so neighbors and duplicates do not count).
3. Test each edge of one triangle against the other triangle, and the other way around, with the
   Moller-Trumbore test in segment form: `0 < t < 1` and the hit point strictly inside the triangle.
   The tolerance is `1e-9`, relative to the edge lengths.
4. Count a pair once.

Coplanar touching is not counted: an edge that lies in the plane of the other triangle is treated as
parallel. Contact only on an edge or a corner is not counted either.

The text report adds `Self-intersections: K` and the JSON key `"self_intersections": K`. A count above 0
adds `self-intersections` to the defects (exit 1). When the mesh has more than `N` triangles, the
line is `Self-intersections: skipped (N triangles cap)`, the JSON value is `null`, and the check does
not fail. `samples/overlap_cubes.obj` holds two clean cubes that cross each other: it passes without
the option and fails with it.

## Repair (`--repair IN OUT.stl [--ascii] [--weld TOL] [--fill-holes [MAX]]`)

1. Remove degenerate and duplicate triangles (same rules as the checks).
2. Group the faces into patches joined by 2-face edges and walk each patch breadth first. Each face
   gets a flag: wound like the first face of the patch, or against it.
3. A closed patch is turned so that its signed volume is positive. An open patch keeps its majority
   winding and flips the smaller group.
4. Recompute every stored normal from the winding.
5. With `--fill-holes`, fill simple holes (see below).
6. Write the new file, read it back, and print the normal report for it.

The exit code is 0 when the repaired file passes. Without `--fill-holes`, repair does not fill holes,
and it never splits non-manifold edges or moves vertices.

### Hole filling (`--fill-holes [MAX]`)

`MAX` is the largest loop to fill, in edges (default 64, minimum 3).

1. Collect the open edges: edges used by exactly one kept face. Keep the direction in which the face
   walks each edge.
2. Chain the open edges into loops: the edge that ends at a vertex continues with the edge that starts
   there.
3. Skip a loop when a vertex on it has two outgoing open edges, when the chain does not close, or when
   it has more than `MAX` edges.
4. Fill each loop with a fan of triangles around the loop centroid. Each new triangle walks its open
   edge in the opposite direction, so the winding stays consistent.

The repair report adds `Holes filled: K` (only with the option). The fan is correct for flat or nearly
flat convex holes; it does not check that the new triangles stay clear of other faces. A fin (an edge
used by 3 faces) is not touched, because its open edges do not close a loop. Output of
`stl-inspect --repair samples/cube_hole.stl closed.stl --fill-holes`: the 4-edge hole gets 4 new
triangles, the result has 14 triangles, is watertight and passes (checked by the CTest tests
`cli_fill_holes` and `cli_fill_holes_file_passes`).

Repair does not split non-manifold edges or move vertices, so `samples/mixed_defects.stl` still fails
after repair (its fin stays). Output of
`stl-inspect --repair samples/mixed_defects.stl demo-out/mixed_fixed.stl` from the same CI step:

```text
Repair: samples/mixed_defects.stl -> demo-out/mixed_fixed.stl
  Removed degenerate:    1
  Removed duplicate:     1
  Flipped faces:         0
  Normals rewritten:     0

File: demo-out/mixed_fixed.stl (binary)
  Triangles:             13
  Unique vertices:       9
  Edges:                 20
  Bounding box min:      0 -10 0
  Bounding box max:      10 10 10
  Size:                  10 x 20 x 10
  Surface area:          650
  Signed volume:         1000
  Degenerate triangles:  0
  Duplicate triangles:   0
  Open edges:            2
  Non-manifold edges:    1
  Watertight:            no
  Orientation conflicts: 0
  Inverted faces:        0
  Normal mismatches:     0
  Result:                FAIL (open edges, non-manifold edges)
```

The fix for a flipped face is checked in CTest (`cli_repair` reports 2 flipped faces on
`samples/flipped_face.stl`, and `cli_repaired_file_passes` checks the new file).

## Conversion (`--convert IN OUT.stl [--ascii] [--scale F | --units FROM:TO]`)

Reads STL or OBJ and writes binary STL, or ASCII STL with `--ascii`. `--scale F` multiplies every
coordinate by `F > 0`. `--units FROM:TO` sets `F` from a unit pair; units are `mm`, `cm`, `m`, `in` and
`ft` (so `in:mm` is 25.4). Normals do not change under a uniform positive scale. Binary STL stores 32-bit
floats, so large scale factors can lose precision.

Output of `stl-inspect --convert samples/pyramid.obj demo-out/pyramid_in.stl --units mm:in` from CI:

```text
wrote demo-out/pyramid_in.stl (6 triangles, binary, scale 0.0393701)
```

The printed scale is rounded to 6 significant digits; the conversion uses the full value 1/25.4.

## SVG wireframe (`--svg IN OUT.svg`)

Writes one SVG with three orthographic views side by side: front (X-Z), top (X-Y) and right (Y-Z).
Each unique welded edge is drawn once per view as one `<path>`. All views share one scale: the largest
dimension of the part is 240 px. There is no hidden-line removal, so edges at the back show through.
An edge that points straight at the viewer becomes a zero-length segment in that view.

Wireframe of the `two-cubes` synthetic mesh, written by the CI Linux job
(`stl-inspect --svg ci-out/two_cubes.stl ci-out/wireframe.svg`, uploaded as the `samples` artifact):

![Front, top and right wireframe views of two cubes](docs/wireframe.svg)

## OBJ input

Any command that takes a mesh reads Wavefront OBJ when the file name ends in `.obj` (any case).
Only `v` and `f` lines are used. All `v` lines are read first, so a face can use a vertex that comes
later in the file. A line that ends in `\` continues on the next line. Face tokens can be `7`, `7/2`,
`7//3` or `7/2/3`; an index above the vertex count is an error. Negative indices count back from the
last vertex before the face line. Polygons with more than 3 corners are split into a triangle fan, so they
must be convex. `#` starts a comment. `samples/pyramid.obj` is a square pyramid with a quad base that
uses all of these forms. The format is printed as `(obj)`.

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
| Self-intersections (`--self-intersect`) | Pairs of triangles with no shared vertex where an edge of one crosses the inside of the other. Coplanar touching is not counted. Skipped above the triangle cap. |

## Synthetic meshes

`--generate KIND` and `--demo` build meshes in code, with no script:

- `cube`: a closed cube, 12 triangles. Passes.
- `cube-hole`: the cube without its top face. 4 open edges.
- `flipped-face`: the cube with the top face wound the wrong way. 4 orientation conflicts, 2 inverted faces.
- `two-cubes`: the cube plus a second cube two sizes away along X and Z, so it floats. 2 shells, passes.

`samples/` holds ASCII copies of the first three plus `mixed_defects.stl` (one degenerate triangle,
one duplicate, one fin that makes a non-manifold edge and 2 open edges), `pyramid.obj` and
`overlap_cubes.obj` (two clean cubes that cross each other).

## Design notes

- One library holds the logic: `src/stl.cpp` has STL parsing, writing, analysis, output and the
  generators; `src/ops.cpp` has the OBJ reader, mass properties, printability, repair, units and SVG.
  `src/main.cpp` is only argument handling.
- Binary values are decoded byte by byte as little endian, so the code does not depend on host byte order.
- Topology uses `std::map` keyed on welded vertex ids. This is O(n log n) and simple; a hash map would be
  faster on very large meshes.
- Tests are a plain executable (`tests/test_stl.cpp`) with a small `CHECK` macro, registered with CTest.
  CTest also runs the CLI to check its exit codes and output. The CI run has 25 CTest tests (1 unit
  executable and 24 CLI tests), and all 25 pass on Linux GCC and Windows MSVC.

## Limits

- The code is compiled and tested only in GitHub Actions (`.github/workflows/ci.yml`, Linux GCC and
  Windows MSVC). Other compilers and platforms are not tested.
- No unit detection (`--units` is a stated conversion).
- The self-intersection check is O(n^2) and is skipped above its triangle cap. It does not count
  coplanar overlap.
- Hole filling uses a centroid fan: it suits flat or nearly flat convex holes, and it skips loops that
  touch themselves or are not closed.
- Overhang ignores support from other parts of the mesh: a downward face directly above another
  surface still counts.
- OBJ: no materials, groups or curves.
- The weld grid can split two points that are closer than the tolerance but fall on either side of a
  grid line. Coordinates divided by the tolerance must fit in a 64-bit integer.
- The inverted-face count is a majority vote per patch. On a mesh where half the faces are flipped,
  the choice of which half is "inverted" is arbitrary.
- The whole file is read into memory.

All data in this repository is synthetic.

## License

MIT. See `LICENSE`.
